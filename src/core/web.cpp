#include "core/web.h"

#include "core/data_file.h"

#include <winhttp.h>

#include <algorithm>
#include <memory>

namespace gz {
namespace {

struct Closer {
    void operator()(HINTERNET handle) const { WinHttpCloseHandle(handle); }
};
using Handle = std::unique_ptr<void, Closer>;

WebAnswer failed() {
    const DWORD error = GetLastError();
    return {.error = error != 0 ? error : ERROR_GEN_FAILURE};
}

}  // namespace

Web::Web()
    : session_(WinHttpOpen(L"unpauz0r", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                           WINHTTP_NO_PROXY_BYPASS, 0)) {
    if (session_ != nullptr) {
        WinHttpSetTimeouts(session_, 10000, 10000, 10000, 15000);
    }
}

Web::~Web() {
    if (session_ != nullptr) {
        WinHttpCloseHandle(session_);
    }
}

WebAnswer Web::get(const std::string& url, const std::string& key, size_t mostBytes) const {
    if (std::ranges::any_of(key, [](char c) { return c <= ' ' || c > '~'; })) {
        return {.error = ERROR_INVALID_PARAMETER};  // It could add lines to what is asked.
    }
    const std::wstring address = toWide(url);
    URL_COMPONENTS parts{.dwStructSize = sizeof(parts)};
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts)) {
        return failed();
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const bool isEncrypted = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!isEncrypted && host != L"127.0.0.1") {
        return {.error = ERROR_WINHTTP_SECURE_FAILURE};
    }
    if (session_ == nullptr) {
        return {.error = ERROR_WINHTTP_CANNOT_CONNECT};
    }
    const Handle connection(WinHttpConnect(session_, host.c_str(), parts.nPort, 0));
    if (!connection) {
        return failed();
    }
    const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) +
                              std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    const Handle request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_ESCAPE_DISABLE |
                                                (isEncrypted ? WINHTTP_FLAG_SECURE : 0u)));
    // Inget om användaren följer med: no cookies, inga namn och inga jävla lösenord från Windows.
    DWORD without = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!request ||
        !WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &without, sizeof(without))) {
        return failed();
    }
    const std::wstring header = key.empty() ? L"" : L"Authorization: Bearer " + toWide(key);
    if (!header.empty() &&
        !WinHttpAddRequestHeaders(request.get(), header.c_str(), static_cast<DWORD>(-1),
                                  WINHTTP_ADDREQ_FLAG_ADD)) {
        return failed();
    }
    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0,
                            0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        return failed();
    }
    WebAnswer answer;
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        return failed();
    }
    answer.status = static_cast<int>(status);
    std::string part(64 * 1024, '\0');
    while (true) {
        DWORD count = 0;
        if (!WinHttpReadData(request.get(), part.data(), static_cast<DWORD>(part.size()), &count)) {
            return failed();
        }
        if (count == 0) {
            return answer;
        }
        if (answer.bytes.size() + count > mostBytes) {
            return {.error = ERROR_FILE_TOO_LARGE};
        }
        answer.bytes.append(part, 0, count);
    }
}

}  // namespace gz
