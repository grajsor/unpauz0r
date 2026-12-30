#include "ui/picture.h"

#include <objidl.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)

namespace gz {
namespace {

constexpr int kKept = 512;     // Pixels of a picture of the user's own.
constexpr int kLargest = 256;

bool start() {
    static const bool started = [] {
        ULONG_PTR token = 0;
        const Gdiplus::GdiplusStartupInput input;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    return started;
}

using Picture = std::unique_ptr<Gdiplus::Bitmap>;

Picture blank(int size) {
    auto picture = std::make_unique<Gdiplus::Bitmap>(size, size, PixelFormat32bppARGB);
    return picture->GetLastStatus() == Gdiplus::Ok ? std::move(picture) : nullptr;
}

// The square of it that counts. `size` is that of the side, or 0 for as many pixels as there are, up to
// kKept.
Picture square(Gdiplus::Bitmap& image, int size) {
    const int width = static_cast<int>(image.GetWidth());
    const int height = static_cast<int>(image.GetHeight());
    const int side = std::min(width, height);
    if (image.GetLastStatus() != Gdiplus::Ok || side <= 0) {
        return nullptr;
    }
    const int wanted = size != 0 ? size : std::min(side, kKept);
    // Cut first, or the scaling would mix in what is beside it.
    const Picture cut(image.Clone((width - side) / 2, 0, side, side, PixelFormat32bppARGB));
    if (!cut || cut->GetLastStatus() != Gdiplus::Ok) {
        return nullptr;
    }
    Picture result = blank(wanted);
    if (!result) {
        return nullptr;
    }
    Gdiplus::Graphics graphics(result.get());
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    Gdiplus::ImageAttributes edges;  // Or it would fade out there.
    edges.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
    const Gdiplus::Status drawn =
        graphics.DrawImage(cut.get(), Gdiplus::Rect(0, 0, wanted, wanted), 0, 0, side, side,
                           Gdiplus::UnitPixel, &edges);
    return drawn == Gdiplus::Ok ? std::move(result) : nullptr;
}

HICON iconOf(Gdiplus::Bitmap& picture) {
    HICON icon = nullptr;
    return picture.GetHICON(&icon) == Gdiplus::Ok ? icon : nullptr;
}

// The bytes of an entry in the list of an icon are the same in a file and in a program up to there.
int largestIn(const uint8_t* list, size_t size, size_t entry) {
    constexpr size_t kHead = 6;
    if (size < kHead) {
        return 0;
    }
    const size_t count = std::min<size_t>(list[4] | list[5] << 8, (size - kHead) / entry);
    int largest = 0;
    for (size_t i = 0; i < count; ++i) {
        const int width = list[kHead + i * entry];
        largest = std::max(largest, width == 0 ? kLargest : width);
    }
    return largest;
}

HICON extract(const std::wstring& file, int size, int index) {
    HICON icon = nullptr;
    UINT id = 0;
    // 0 is for a file without icons, and UINT_MAX for one that cannot be read.
    const UINT count = PrivateExtractIconsW(file.c_str(), index, size, size, &icon, &id, 1, 0);
    return count != 0 && count != UINT_MAX ? icon : nullptr;
}

// Row by row from the top. Empty if it cannot be read.
std::vector<uint32_t> drawn(HICON icon, int size, UINT part) {
    std::vector<uint32_t> pixels(static_cast<size_t>(size) * size);
    BITMAPINFO format{{sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB}};
    void* bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = CreateDIBSection(dc, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool done = false;
    if (bitmap != nullptr) {
        const HGDIOBJ before = SelectObject(dc, bitmap);
        done = DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, part) != 0;
        GdiFlush();
        std::memcpy(pixels.data(), bits, pixels.size() * sizeof(uint32_t));
        SelectObject(dc, before);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    return done ? pixels : std::vector<uint32_t>();
}

// The same, with what can be seen through.
std::vector<uint32_t> pixelsOf(HICON icon, int size) {
    std::vector<uint32_t> pixels = drawn(icon, size, DI_NORMAL);
    // Old icons have no such value for their pixels, but a mask: black where they can be seen.
    if (std::ranges::none_of(pixels, [](uint32_t pixel) { return pixel >> 24 != 0; })) {
        const std::vector<uint32_t> mask = drawn(icon, size, DI_MASK);
        for (size_t i = 0; i < std::min(mask.size(), pixels.size()); ++i) {
            pixels[i] = (mask[i] & 0xFFFFFF) == 0 ? pixels[i] | 0xFF000000 : 0;
        }
    }
    return pixels;
}

Picture enlarged(const std::vector<uint32_t>& pixels, int from, int size) {
    Picture result = blank(size);
    Gdiplus::BitmapData data;
    const Gdiplus::Rect all(0, 0, size, size);
    if (!result || result->LockBits(&all, Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &data) !=
                       Gdiplus::Ok) {
        return nullptr;
    }
    const int times = size / from;
    const int edge = (size - from * times) / 2;
    for (int y = 0; y < size; ++y) {
        auto* const row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(data.Scan0) + y * data.Stride);
        for (int x = 0; x < size; ++x) {
            const int column = x < edge ? from : (x - edge) / times;
            const int line = y < edge ? from : (y - edge) / times;
            row[x] = column < from && line < from ? pixels[static_cast<size_t>(line * from + column)] : 0;
        }
    }
    result->UnlockBits(&data);
    return result;
}

int sizeOf(const std::vector<int>& sizes, int index) {
    return index >= 0 && static_cast<size_t>(index) < sizes.size() ? sizes[static_cast<size_t>(index)] : 0;
}

// Null for anything but a png or jpg: GDI+ also reads kinds of files that are more like programs.
Picture pictureFrom(const std::string& bytes, int size) {
    constexpr UINT kMost = 4096;
    if ((!bytes.starts_with("\x89PNG\r\n\x1a\n") && !bytes.starts_with("\xFF\xD8\xFF")) || !start()) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()),
                                    static_cast<UINT>(bytes.size())));
    if (!stream) {
        return nullptr;
    }
    Gdiplus::Bitmap image(stream.Get());
    if (image.GetLastStatus() != Gdiplus::Ok || image.GetWidth() > kMost || image.GetHeight() > kMost) {
        return nullptr;
    }
    return square(image, size);
}

CLSID pngEncoder() {
    // Part of GDI+ since its first version.
    return {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
}

}  // namespace

HICON iconFromPicture(const std::wstring& file, int size) {
    if (!start() || size <= 0) {
        return nullptr;
    }
    Gdiplus::Bitmap image(file.c_str());
    const Picture picture = square(image, size);
    return picture ? iconOf(*picture) : nullptr;
}

HICON iconFromBytes(const std::string& bytes, int size) {
    const Picture picture = size > 0 ? pictureFrom(bytes, size) : nullptr;
    return picture ? iconOf(*picture) : nullptr;
}

bool saveAsPicture(const std::string& bytes, const std::wstring& to) {
    const Picture picture = pictureFrom(bytes, 0);
    const CLSID png = pngEncoder();
    return picture && picture->Save(to.c_str(), &png) == Gdiplus::Ok;
}

std::vector<int> iconSizes(const std::wstring& file) {
    std::vector<int> sizes;
    if (const HMODULE program = LoadLibraryExW(
            file.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)) {
        EnumResourceNamesW(
            program, RT_GROUP_ICON,
            [](HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR result) -> BOOL {
                const HRSRC found = FindResourceW(module, name, type);
                const HGLOBAL loaded = found != nullptr ? LoadResource(module, found) : nullptr;
                const void* const list = loaded != nullptr ? LockResource(loaded) : nullptr;
                // Also one that cannot be read, as the others are counted from the first.
                reinterpret_cast<std::vector<int>*>(result)->push_back(
                    list == nullptr ? 0
                                    : largestIn(static_cast<const uint8_t*>(list),
                                                SizeofResource(module, found), 14));
                return TRUE;
            },
            reinterpret_cast<LONG_PTR>(&sizes));
        FreeLibrary(program);
        return sizes;
    }
    std::ifstream stream(std::filesystem::path(file), std::ios::binary);
    std::vector<uint8_t> list(6 + 16 * 64);
    stream.read(reinterpret_cast<char*>(list.data()), static_cast<std::streamsize>(list.size()));
    list.resize(static_cast<size_t>(stream.gcount()));
    if (list.size() > 6 && list[0] == 0 && list[1] == 0 && list[2] == 1 && list[3] == 0) {
        sizes.push_back(largestIn(list.data(), list.size(), 16));
    }
    return sizes;
}

HICON iconFromProgram(const std::wstring& file, int size, int index) {
    const int largest = sizeOf(iconSizes(file), index);
    if (largest == 0 || size / largest < 2 || !start()) {
        return extract(file, size, index);
    }
    const HICON little = extract(file, largest, index);
    if (little == nullptr) {
        return nullptr;
    }
    const std::vector<uint32_t> pixels = pixelsOf(little, largest);
    DestroyIcon(little);
    const Picture picture = pixels.empty() ? nullptr : enlarged(pixels, largest, size);
    const HICON icon = picture ? iconOf(*picture) : nullptr;
    return icon != nullptr ? icon : extract(file, size, index);
}

bool copyAsPicture(const std::wstring& from, const std::wstring& to, int index) {
    if (!start()) {
        return false;
    }
    Picture picture;
    if (const int largest = sizeOf(iconSizes(from), index); largest != 0) {
        if (const HICON icon = extract(from, largest, index)) {
            const std::vector<uint32_t> pixels = pixelsOf(icon, largest);
            DestroyIcon(icon);
            picture = pixels.empty() ? nullptr : enlarged(pixels, largest, largest);
        }
    } else {
        Gdiplus::Bitmap image(from.c_str());
        picture = square(image, 0);
    }
    const CLSID png = pngEncoder();
    return picture && picture->Save(to.c_str(), &png) == Gdiplus::Ok;
}

}  // namespace gz
