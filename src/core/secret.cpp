#include "core/secret.h"

#include <windows.h>
#include <dpapi.h>

#include <charconv>
#include <format>
#include <vector>

namespace gz {

std::string protect(const std::string& secret) {
    DATA_BLOB in{static_cast<DWORD>(secret.size()),
                 reinterpret_cast<BYTE*>(const_cast<char*>(secret.data()))};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return {};
    }
    std::string digits;
    for (DWORD i = 0; i < out.cbData; ++i) {
        digits += std::format("{:02x}", out.pbData[i]);
    }
    LocalFree(out.pbData);
    return digits;
}

std::optional<std::string> unprotect(const std::string& digits) {
    if (digits.empty() || digits.size() % 2 != 0) {
        return std::nullopt;
    }
    std::vector<BYTE> bytes(digits.size() / 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        const char* const at = digits.data() + 2 * i;
        if (const auto [end, error] = std::from_chars(at, at + 2, bytes[i], 16);
            error != std::errc() || end != at + 2) {
            return std::nullopt;
        }
    }
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return std::nullopt;
    }
    std::string secret(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return secret;
}

}  // namespace gz
