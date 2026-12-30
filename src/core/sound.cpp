#include "core/sound.h"

#include <audiopolicy.h>
#include <devicetopology.h>
#include <inspectable.h>
#include <mmdeviceapi.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <utility>

namespace gz {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::wstring_view kPrefix = L"\\\\?\\SWD#MMDEVAPI#";
constexpr std::wstring_view kSuffix = L"#{e6327cad-dcec-4949-ae8a-991e976a79d2}";

// Windows.Media.Internal.AudioPolicyConfig, which the volume mixer of Windows uses. Not documented.
// Only the methods that are used have their real form. The ones before them keep their place.
struct IPolicyConfig : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE addVolumeContextChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeVolumeContextChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE addRingerChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeRingerChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE setGroupGain() = 0;
    virtual HRESULT STDMETHODCALLTYPE getGroupGain() = 0;
    virtual HRESULT STDMETHODCALLTYPE getActiveGroup() = 0;
    virtual HRESULT STDMETHODCALLTYPE getGroups() = 0;
    virtual HRESULT STDMETHODCALLTYPE getVolumeContext() = 0;
    virtual HRESULT STDMETHODCALLTYPE setGroupMute() = 0;
    virtual HRESULT STDMETHODCALLTYPE getGroupMute() = 0;
    virtual HRESULT STDMETHODCALLTYPE setRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE getRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE setChatApp() = 0;
    virtual HRESULT STDMETHODCALLTYPE resetChatApp() = 0;
    virtual HRESULT STDMETHODCALLTYPE getChatApp() = 0;
    virtual HRESULT STDMETHODCALLTYPE getChatApps() = 0;
    virtual HRESULT STDMETHODCALLTYPE addChatChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeChatChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE setOutput(UINT pid, EDataFlow flow, ERole role,
                                                HSTRING id) = 0;
    virtual HRESULT STDMETHODCALLTYPE getOutput(UINT pid, EDataFlow flow, ERole role,
                                                HSTRING* id) = 0;
    // The next one forgets the choices for all programs. Never to be called. Rör den inte, för satan!
};
constexpr IID kPolicyConfig{
    0xab3d4648, 0xe242, 0x459f, {0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24}};
constexpr IID kPolicyConfigBefore21H2{
    0x2a59116d, 0x6c4f, 0x45e0, {0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58}};

// PKEY_Device_DeviceDesc and PKEY_DeviceInterface_FriendlyName, whose header only declares them.
constexpr PROPERTYKEY kOutputName{
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 2};
constexpr PROPERTYKEY kOutputDevice{
    {0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 2};

struct HStringDeleter {
    void operator()(HSTRING__* text) const { WindowsDeleteString(text); }
};
using HString = std::unique_ptr<HSTRING__, HStringDeleter>;

HString makeHString(const std::wstring& text) {
    HSTRING result = nullptr;
    WindowsCreateString(text.c_str(), static_cast<UINT32>(text.size()), &result);
    return HString(result);
}

HRESULT openPolicy(ComPtr<IPolicyConfig>& policy) {
    const HString name = makeHString(L"Windows.Media.Internal.AudioPolicyConfig");
    HRESULT result = E_FAIL;
    for (const IID& id : {kPolicyConfig, kPolicyConfigBefore21H2}) {
        result = RoGetActivationFactory(
            name.get(), id, reinterpret_cast<void**>(policy.ReleaseAndGetAddressOf()));
        if (SUCCEEDED(result)) {
            break;
        }
    }
    return result;
}

std::vector<ComPtr<IMMDevice>> playingDevices() {
    std::vector<ComPtr<IMMDevice>> devices;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> all;
    UINT count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)) ||
        FAILED(all->GetCount(&count))) {
        return devices;
    }
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (SUCCEEDED(all->Item(i, &device))) {
            devices.push_back(std::move(device));
        }
    }
    return devices;
}

template <typename T>
HRESULT activate(IMMDevice& device, ComPtr<T>& result) {
    return device.Activate(__uuidof(T), CLSCTX_ALL, nullptr,
                           reinterpret_cast<void**>(result.ReleaseAndGetAddressOf()));
}

// What is at the other end of the cable. False for anything but a screen.
bool readSink(IMMDevice& device, KSJACK_SINK_INFORMATION& sink) {
    ComPtr<IDeviceTopology> topology;
    ComPtr<IConnector> own;
    ComPtr<IConnector> other;
    ComPtr<IPart> part;
    ComPtr<IKsJackSinkInformation> information;
    return SUCCEEDED(activate(device, topology)) && SUCCEEDED(topology->GetConnector(0, &own)) &&
           SUCCEEDED(own->GetConnectedTo(&other)) && SUCCEEDED(other.As(&part)) &&
           SUCCEEDED(part->Activate(CLSCTX_ALL, IID_PPV_ARGS(&information))) &&
           SUCCEEDED(information->GetJackSinkInformation(&sink));
}

std::wstring textAt(IPropertyStore& properties, const PROPERTYKEY& key) {
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring text;
    if (SUCCEEDED(properties.GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal != nullptr) {
        text = value.pwszVal;
    }
    PropVariantClear(&value);
    return text;
}

std::wstring idOf(IMMDevice& device) {
    LPWSTR id = nullptr;
    std::wstring result;
    if (SUCCEEDED(device.GetId(&id))) {
        result = id;
    }
    CoTaskMemFree(id);
    return result;
}

std::wstring defaultOutput() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      IID_PPV_ARGS(&enumerator))) &&
                   SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))
               ? idOf(*device.Get())
               : std::wstring();
}

// Told by Windows on threads of its own.
class OutputListener
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
public:
    IFACEMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return onChange(); }
    IFACEMETHODIMP OnDeviceAdded(LPCWSTR) override { return onChange(); }
    IFACEMETHODIMP OnDeviceRemoved(LPCWSTR) override { return onChange(); }
    IFACEMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        return flow == eRender && role == eMultimedia ? onChange() : S_OK;
    }
    IFACEMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

    std::atomic<bool> changed = false;

private:
    HRESULT onChange() {
        changed = true;
        return S_OK;
    }
};

using Volume = ComPtr<ISimpleAudioVolume>;

bool setMute(ISimpleAudioVolume& volume, bool on) {
    BOOL muted = FALSE;
    return SUCCEEDED(volume.GetMute(&muted)) &&
           ((muted != FALSE) == on || SUCCEEDED(volume.SetMute(on, nullptr)));
}

// All that the program plays or has played on the device.
std::vector<ComPtr<IAudioSessionControl>> sessionsOf(IMMDevice& device, DWORD pid) {
    std::vector<ComPtr<IAudioSessionControl>> result;
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    int count = 0;
    if (FAILED(activate(device, manager)) || FAILED(manager->GetSessionEnumerator(&sessions)) ||
        FAILED(sessions->GetCount(&count))) {
        return result;
    }
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> details;
        DWORD owner = 0;
        if (SUCCEEDED(sessions->GetSession(i, &control)) && SUCCEEDED(control.As(&details)) &&
            SUCCEEDED(details->GetProcessId(&owner)) && owner == pid) {
            result.push_back(std::move(control));
        }
    }
    return result;
}

std::vector<Volume> volumesOf(IMMDevice& device, DWORD pid) {
    std::vector<Volume> result;
    for (const ComPtr<IAudioSessionControl>& session : sessionsOf(device, pid)) {
        if (Volume volume; SUCCEEDED(session.As(&volume))) {
            result.push_back(std::move(volume));
        }
    }
    return result;
}

bool isPlaying(IAudioSessionControl& session) {
    AudioSessionState state = AudioSessionStateExpired;
    return SUCCEEDED(session.GetState(&state)) && state == AudioSessionStateActive;
}

}  // namespace

class Sound::Watch {
public:
    Watch() : listener_(Microsoft::WRL::Make<OutputListener>()) {
        works_ = listener_ != nullptr &&
                 SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                            IID_PPV_ARGS(&enumerator_))) &&
                 SUCCEEDED(enumerator_->RegisterEndpointNotificationCallback(listener_.Get()));
    }
    ~Watch() {
        if (works_) {
            enumerator_->UnregisterEndpointNotificationCallback(listener_.Get());
        }
    }
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

    bool works() const { return works_; }
    bool takeChanged() { return listener_->changed.exchange(false); }

private:
    ComPtr<OutputListener> listener_;
    ComPtr<IMMDeviceEnumerator> enumerator_;  // Tells the listener for as long as it is there.
    bool works_ = false;
};

struct Sound::Streams {
    std::map<DWORD, std::map<std::wstring, std::vector<Volume>>> muted;
};

Sound::Sound() : streams_(std::make_unique<Streams>()) {}

Sound::~Sound() = default;

OutputLookup findOutput(const std::vector<SoundOutput>& outputs,
                        const std::vector<Monitor>& monitors, const MonitorId& monitor) {
    const auto sameModel = [&](const auto& other) {
        // Högtalare har ingen tillverkare, och det har inte varenda skitskärm heller.
        return !other.maker.empty() && other.maker == monitor.maker &&
               other.product == monitor.product;
    };
    const auto found = std::ranges::find_if(outputs, sameModel);
    if (found == outputs.end()) {
        return {};
    }
    if (std::ranges::count_if(outputs, sameModel) > 1 ||
        std::ranges::count_if(monitors, sameModel, &Monitor::id) > 1) {
        return {OutputMatch::Ambiguous, {}};
    }
    return {OutputMatch::Found, found->id};
}

OutputId outputId(const SoundOutput& output) {
    return {output.id, output.name, output.device, output.maker, output.product};
}

OutputLookup findSavedOutput(const std::vector<SoundOutput>& outputs, const OutputId& saved) {
    if (std::ranges::find(outputs, saved.id, &SoundOutput::id) != outputs.end()) {
        return {OutputMatch::Found, saved.id};
    }
    const auto isSame = [&](const SoundOutput& output) {
        return output.maker == saved.maker && output.product == saved.product &&
               (!saved.maker.empty() ||
                (output.name == saved.name && output.device == saved.device));
    };
    const auto found = std::ranges::find_if(outputs, isSame);
    if (found == outputs.end()) {
        return {};
    }
    return std::ranges::count_if(outputs, isSame) > 1
               ? OutputLookup{OutputMatch::Ambiguous, {}}
               : OutputLookup{OutputMatch::Found, found->id};
}

std::wstring outputLabel(const OutputId& output) {
    const std::wstring& device = output.device;
    if (output.name.empty()) {
        return device.empty() ? L"unnamed output" : device;
    }
    return output.maker.empty() && !device.empty() ? output.name + L" · " + device : output.name;
}

std::wstring packOutputId(const std::wstring& id) {
    return id.empty() ? id : std::wstring(kPrefix) + id + std::wstring(kSuffix);
}

std::wstring unpackOutputId(std::wstring_view packed) {
    if (packed.starts_with(kPrefix) && packed.ends_with(kSuffix) &&
        packed.size() >= kPrefix.size() + kSuffix.size()) {
        packed.remove_prefix(kPrefix.size());
        packed.remove_suffix(kSuffix.size());
    }
    return std::wstring(packed);
}

std::vector<SoundOutput> Sound::outputs() {
    std::vector<SoundOutput> result;
    const std::wstring usual = defaultOutput();
    for (const ComPtr<IMMDevice>& device : playingDevices()) {
        SoundOutput output{.id = idOf(*device.Get())};
        if (output.id.empty()) {
            continue;
        }
        KSJACK_SINK_INFORMATION sink{};
        if (readSink(*device.Get(), sink)) {
            output.maker = decodeMaker(sink.ManufacturerId);
            output.product = output.maker.empty() ? 0 : sink.ProductId;
        }
        if (ComPtr<IPropertyStore> properties;
            SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
            output.name = textAt(*properties.Get(), kOutputName);
            output.device = textAt(*properties.Get(), kOutputDevice);
        }
        output.isDefault = output.id == usual;
        result.push_back(std::move(output));
    }
    return result;
}

bool Sound::outputsChanged() {
    if (!watch_) {
        watch_ = std::make_unique<Watch>();
        return true;
    }
    return !watch_->works() || watch_->takeChanged();
}

void Sound::stopWatching() { watch_.reset(); }

std::optional<std::wstring> Sound::chosen(DWORD pid) {
    ComPtr<IPolicyConfig> policy;
    HSTRING id = nullptr;
    if (FAILED(openPolicy(policy)) ||
        FAILED(policy->getOutput(pid, eRender, eMultimedia, &id))) {
        return std::nullopt;
    }
    const HString owned(id);
    UINT32 length = 0;
    const wchar_t* const text = WindowsGetStringRawBuffer(id, &length);
    return unpackOutputId({text, length});
}

DWORD Sound::choose(DWORD pid, const std::wstring& id) {
    if (pid == 0) {
        return ERROR_INVALID_PARAMETER;
    }
    ComPtr<IPolicyConfig> policy;
    HRESULT result = openPolicy(policy);
    const HString packed = makeHString(packOutputId(id));
    if (SUCCEEDED(result)) {
        result = policy->setOutput(pid, eRender, eMultimedia, packed.get());
    }
    if (SUCCEEDED(result)) {
        result = policy->setOutput(pid, eRender, eConsole, packed.get());
        if (FAILED(result)) {
            policy->setOutput(pid, eRender, eMultimedia, nullptr);  // Not one half of it.
        }
    }
    if (result == E_INVALIDARG) {
        return ERROR_NOT_READY;  // Windows har ingen jävla aning om att programmet låter ännu.
    }
    return FAILED(result) ? static_cast<DWORD>(result) : 0;
}

std::vector<std::wstring> Sound::playsOn(DWORD pid) {
    std::vector<std::wstring> outputs;
    for (const ComPtr<IMMDevice>& device : playingDevices()) {
        if (std::ranges::any_of(sessionsOf(*device.Get(), pid),
                                [](const auto& session) { return isPlaying(*session.Get()); })) {
            outputs.push_back(idOf(*device.Get()));
        }
    }
    return outputs;
}

std::vector<std::wstring> Sound::mute(DWORD pid) {
    std::vector<std::wstring> outputs;
    for (const ComPtr<IMMDevice>& device : playingDevices()) {
        std::vector<Volume> volumes = volumesOf(*device.Get(), pid);
        std::erase_if(volumes, [](const Volume& volume) { return !setMute(*volume.Get(), true); });
        if (!volumes.empty()) {
            const std::wstring id = idOf(*device.Get());
            outputs.push_back(id);
            streams_->muted[pid][id] = std::move(volumes);
        }
    }
    return outputs;
}

std::vector<std::wstring> Sound::unmute(DWORD pid, const std::vector<std::wstring>& outputs) {
    std::vector<std::wstring> done;
    const auto finish = [&](const std::wstring& id, const std::vector<Volume>& volumes) {
        const auto unmuted = [](const Volume& volume) { return setMute(*volume.Get(), false); };
        if (std::ranges::count_if(volumes, unmuted) > 0 &&
            std::ranges::find(done, id) == done.end()) {
            done.push_back(id);
        }
    };
    for (const ComPtr<IMMDevice>& device : playingDevices()) {
        if (const std::wstring id = idOf(*device.Get()); std::ranges::find(outputs, id) != outputs.end()) {
            finish(id, volumesOf(*device.Get(), pid));
            // De från ett program som har slutat kanske inte står kvar, vad fan man än gör.
            if (const auto held = streams_->muted.find(pid); held != streams_->muted.end()) {
                finish(id, held->second[id]);
                held->second.erase(id);
            }
        }
    }
    return done;
}

void Sound::forget(DWORD pid) {
    streams_->muted.erase(pid);
}

}  // namespace gz
