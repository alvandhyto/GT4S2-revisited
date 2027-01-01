// The mod store's HTTPS on Linux and macOS: the system's libcurl, with the system's certificates (store/http.h).

#include <SDL3/SDL_platform_defines.h>

#if !defined(_WIN32) && !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_IOS)

#include "gt4r/store/http.h"

#include "base/log.h"

#include <SDL3/SDL_loadso.h>

#include <cstdlib>
#include <type_traits>
#include <utility>

namespace gt4r::http {

namespace {

// libcurl's interface, which has kept these numbers since its version 7.
constexpr int kLong = 0, kPointer = 10000, kFunction = 20000;
enum Option : int {
    kUrl = kPointer + 2, kWriteData = kPointer + 1, kWrite = kFunction + 11, kHeader = kFunction + 79, kHeaderData = kPointer + 29,
    kErrorBuffer = kPointer + 10, kAgent = kPointer + 18, kRange = kPointer + 7, kProgress = kFunction + 219, kProgressData = kPointer + 57,
    kNoProgress = kLong + 43, kNoSignal = kLong + 99, kFollow = kLong + 52, kMostRedirects = kLong + 68, kVerifyPeer = kLong + 64, kVerifyHost = kLong + 81,
    kConnectMs = kLong + 156, kSlowBytes = kLong + 19, kSlowSeconds = kLong + 20, kProtocols = kLong + 181, kPostText = kPointer + 15, kPostSize = kLong + 60, kHeaders = kPointer + 23, kRedirectProtocols = kLong + 182,
};
constexpr long kHttp = 1, kHttps = 2;
constexpr int kInfoStatus = 0x200000 + 2;
enum Code { kOk = 0, kNoHost = 6, kNoConnection = 7, kEndedEarly = 18, kTimeout = 28, kSending = 55, kReceiving = 56, kTls = 35, kCertificate = 60, kNoCertificates = 77 };

struct Curl {
    void* (*init)() = nullptr;
    void (*cleanup)(void*) = nullptr;
    void (*reset)(void*) = nullptr;
    int (*setopt)(void*, int, ...) = nullptr;
    int (*perform)(void*) = nullptr;
    int (*getinfo)(void*, int, ...) = nullptr;
    int (*global_init)(long) = nullptr;
    void* (*slist_append)(void*, const char*) = nullptr;
    void (*slist_free)(void*) = nullptr;
    bool ready = false;

    // The library stays loaded: it may have threads and exit handlers of its own.
    static const Curl& get() {
        static const Curl c = [] {
            Curl l;
#if defined(__APPLE__)
            constexpr const char* kNames[] = {"/usr/lib/libcurl.4.dylib"};
#else
            constexpr const char* kNames[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
#endif
            for (const char* name : kNames) {
                SDL_SharedObject* lib = SDL_LoadObject(name);
                if (!lib) continue;
                const auto load = [lib](auto& f, const char* symbol) { return f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(SDL_LoadFunction(lib, symbol)), f != nullptr; };
                l.ready = load(l.global_init, "curl_global_init") && load(l.init, "curl_easy_init") && load(l.cleanup, "curl_easy_cleanup") && load(l.reset, "curl_easy_reset") &&
                          load(l.setopt, "curl_easy_setopt") && load(l.perform, "curl_easy_perform") && load(l.getinfo, "curl_easy_getinfo") &&
                          load(l.slist_append, "curl_slist_append") && load(l.slist_free, "curl_slist_free_all") && l.global_init(3) == 0;
                if (l.ready) break;
            }
            if (!l.ready) LOG_WARN("Mod store: no libcurl on this system");
            return l;
        }();
        return c;
    }
};

struct Call {
    detail::Receiver receiver;
    const Curl& curl;
    void* handle;
    std::string cursor;
    s64 length = -1;
    bool begun = false;

    // (once the headers are through: a redirect's are another answer's)
    void begin() {
        if (std::exchange(begun, true)) return;
        long status = 0;
        curl.getinfo(handle, kInfoStatus, &status);
        receiver.start(int(status), length);
    }
};

size_t on_header(char* data, size_t size, size_t n, void* user) {
    Call& c = *static_cast<Call*>(user);
    const std::string_view line(data, size * n);
    std::string value;
    if (line.rfind("HTTP/", 0) == 0) c.length = -1, c.cursor.clear();
    else if (detail::Receiver::header(line, "content-length", value)) c.length = std::strtoll(value.c_str(), nullptr, 10);
    else if (detail::Receiver::header(line, "x-gtmods-next-cursor", value)) c.cursor = value;
    return size * n;
}
size_t on_piece(char* data, size_t size, size_t n, void* user) {
    Call& c = *static_cast<Call*>(user);
    c.begin();
    return c.receiver.piece(data, size * n) ? size * n : 0;
}
int on_progress(void* user, s64, s64, s64, s64) { return static_cast<Call*>(user)->receiver.stop(); }

std::string failure(int code, const char* detail) {
    switch (code) {
    case kOk: return {};
    case kNoHost:
    case kNoConnection: return "The site cannot be reached. Is this device online?";
    case kTimeout: return "The site stopped answering.";
    case kEndedEarly:
    case kSending:
    case kReceiving: return "The connection to the site was lost.";
    case kTls:
    case kCertificate: return "The connection to the site is not safe: its certificate was not accepted. Is this device's date right?";
    case kNoCertificates: return "This system has no certificates to check the site with.";
    default: return std::string("The connection failed") + (detail && *detail ? std::string(": ") + detail : "") + ".";
    }
}

} // namespace

struct Client::Impl {
    void* handle = nullptr;
};

Client::Client() : impl_(std::make_unique<Impl>()) {}
Client::~Client() {
    if (impl_->handle) Curl::get().cleanup(impl_->handle);
}

Response Client::ask(const Request& r) {
    Response out;
    if (!allowed(r.url)) return out.error = "Not an address of the store.", out;
    const Curl& curl = Curl::get();
    if (!impl_->handle && curl.ready) impl_->handle = curl.init();
    if (!impl_->handle) return out.error = "This system has no libcurl, which the store needs. Install the package curl (or libcurl4).", out;
    void* h = impl_->handle;
    curl.reset(h); // (keeps the connection)
    Call call{detail::Receiver(r, out), curl, h, {}};
    char detail[256] = {}; // (CURL_ERROR_SIZE)
    const long protocols = r.url.rfind("https://", 0) == 0 ? kHttps : kHttp;
    const std::string range = std::to_string(r.from) + "-";
    curl.setopt(h, kUrl, r.url.c_str()), curl.setopt(h, kAgent, kUserAgent), curl.setopt(h, kErrorBuffer, detail);
    curl.setopt(h, kProtocols, protocols), curl.setopt(h, kRedirectProtocols, protocols), curl.setopt(h, kFollow, 1L), curl.setopt(h, kMostRedirects, 5L);
    curl.setopt(h, kVerifyPeer, 1L), curl.setopt(h, kVerifyHost, 2L);
    curl.setopt(h, kNoSignal, 1L), curl.setopt(h, kConnectMs, long(kConnectSeconds) * 1000), curl.setopt(h, kSlowBytes, 1L), curl.setopt(h, kSlowSeconds, long(kStallSeconds));
    curl.setopt(h, kWrite, &on_piece), curl.setopt(h, kWriteData, static_cast<void*>(&call));
    curl.setopt(h, kHeader, &on_header), curl.setopt(h, kHeaderData, static_cast<void*>(&call));
    curl.setopt(h, kProgress, &on_progress), curl.setopt(h, kProgressData, static_cast<void*>(&call)), curl.setopt(h, kNoProgress, 0L);
    if (r.from) curl.setopt(h, kRange, range.c_str());
    void* headers = nullptr;
    if (!r.post.empty()) {
        headers = curl.slist_append(nullptr, "Content-Type: application/json");
        curl.setopt(h, kHeaders, headers), curl.setopt(h, kPostText, r.post.c_str()), curl.setopt(h, kPostSize, long(r.post.size()));
    }
    const int code = curl.perform(h);
    if (headers) curl.setopt(h, kHeaders, static_cast<void*>(nullptr)), curl.slist_free(headers);
    if (code == kOk) call.begin(); // (an answer without a body)
    call.receiver.finish(failure(code, detail));
    out.cursor = call.cursor;
    return out;
}

} // namespace gt4r::http

#endif
