// The mod store's HTTPS on Windows: WinHTTP, with the system's certificates (store/http.h).

#if defined(_WIN32)

#include "gt4r/store/http.h"

#include <windows.h>
#include <winhttp.h>

#include <vector>

namespace gt4r::http {

namespace {

std::wstring wide(std::string_view s) { return std::wstring(s.begin(), s.end()); } // (ASCII: allowed())

struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET v) : h(v) {}
    Handle(const Handle&) = delete;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
};

std::string failure(DWORD code) {
    switch (code) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT: return "The site cannot be reached. Is this device online?";
    case ERROR_WINHTTP_TIMEOUT: return "The site stopped answering.";
    case ERROR_WINHTTP_SECURE_FAILURE: return "The connection to the site is not safe: its certificate was not accepted. Is this device's date right?";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "The connection was lost.";
    default: return "The connection failed (" + std::to_string(code) + ").";
    }
}

std::string header(HINTERNET request, const wchar_t* name) {
    wchar_t text[256];
    DWORD size = sizeof text, index = 0;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, text, &size, &index)) return {};
    std::string out;
    for (const wchar_t* c = text; *c; ++c) out += *c < 0x80 ? char(*c) : '?';
    return out;
}

} // namespace

struct Client::Impl {
    Handle session;
};

Client::Client() : impl_(std::make_unique<Impl>()) {}
Client::~Client() = default;

Response Client::ask(const Request& r) {
    Response out;
    if (!allowed(r.url)) return out.error = "Not an address of the store.", out;
    detail::Receiver receiver(r, out);
    const auto failed = [&] { return receiver.finish(failure(GetLastError())), out; };
    if (!impl_->session.h) {
        impl_->session.h = WinHttpOpen(wide(kUserAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!impl_->session.h) return failed();
        WinHttpSetTimeouts(impl_->session.h, kConnectSeconds * 1000, kConnectSeconds * 1000, kStallSeconds * 1000, kStallSeconds * 1000);
        DWORD versions = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2; // (Windows 7 and 8 leave it off)
        WinHttpSetOption(impl_->session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &versions, sizeof versions);
    }
    const std::wstring url = wide(r.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts, parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return failed();
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    const Handle connection(WinHttpConnect(impl_->session.h, host.c_str(), parts.nPort, 0));
    if (!connection.h) return failed();
    const Handle request(WinHttpOpenRequest(connection.h, r.post.empty() ? L"GET" : L"POST", path.empty() ? L"/" : path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!request.h) return failed();
    const std::wstring range = L"Range: bytes=" + std::to_wstring(r.from) + L"-";
    const std::wstring headers = !r.post.empty() ? L"Content-Type: application/json" : r.from ? range : L"";
    if (!WinHttpSendRequest(request.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : DWORD(-1),
                            r.post.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(r.post.data()), DWORD(r.post.size()), DWORD(r.post.size()), 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return failed();
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    const std::string length = header(request.h, L"Content-Length");
    out.cursor = header(request.h, L"x-gtmods-next-cursor");
    receiver.start(int(status), length.empty() ? -1 : std::strtoll(length.c_str(), nullptr, 10));
    std::vector<u8> piece(64 * 1024);
    for (;;) {
        if (receiver.stop()) break;
        DWORD got = 0;
        if (!WinHttpReadData(request.h, piece.data(), DWORD(piece.size()), &got)) return failed();
        if (!got || !receiver.piece(piece.data(), got)) break;
    }
    receiver.finish({});
    return out;
}

} // namespace gt4r::http

#endif
