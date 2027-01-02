// The mod store's HTTPS on iOS: CFNetwork's streams, with the system's certificates (store/http.h).

#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_IOS)

#include "gt4r/store/http.h"

#include <CFNetwork/CFNetwork.h>
#include <CoreFoundation/CoreFoundation.h>

#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>

#pragma clang diagnostic ignored "-Wdeprecated-declarations" // (NSURLSession, which replaces these, is Objective-C's alone)

namespace gt4r::http {

namespace {

template <class T> struct Ref {
    T v = nullptr;
    explicit Ref(T from) : v(from) {}
    Ref(const Ref&) = delete;
    ~Ref() {
        if (v) CFRelease(v);
    }
};

Ref<CFStringRef> text(const std::string& s) { return Ref<CFStringRef>(CFStringCreateWithCString(nullptr, s.c_str(), kCFStringEncodingUTF8)); }

std::string header(CFHTTPMessageRef message, const char* name) {
    const Ref<CFStringRef> key = text(name), value(CFHTTPMessageCopyHeaderFieldValue(message, key.v));
    char out[256];
    return value.v && CFStringGetCString(value.v, out, sizeof out, kCFStringEncodingUTF8) ? out : std::string();
}

} // namespace

struct Client::Impl {};
Client::Client() = default;
Client::~Client() = default;

Response Client::ask(const Request& r) {
    using Clock = std::chrono::steady_clock;
    Response out;
    if (!allowed(r.url)) return out.error = "Not an address of the store.", out;
    detail::Receiver receiver(r, out);
    const auto end = [&](const char* why) { return receiver.finish(why), out; };
    constexpr const char* kLost = "The site cannot be reached. Is this device online?";
    const Ref<CFStringRef> address = text(r.url), verb = text(r.post.empty() ? "GET" : "POST"), agent_key = text("User-Agent"), agent = text(kUserAgent), range_key = text("Range"),
                           range = text("bytes=" + std::to_string(r.from) + "-");
    const Ref<CFURLRef> url(CFURLCreateWithString(nullptr, address.v, nullptr));
    if (!url.v) return end(kLost);
    const Ref<CFHTTPMessageRef> request(CFHTTPMessageCreateRequest(nullptr, verb.v, url.v, kCFHTTPVersion1_1));
    CFHTTPMessageSetHeaderFieldValue(request.v, agent_key.v, agent.v);
    if (r.from) CFHTTPMessageSetHeaderFieldValue(request.v, range_key.v, range.v);
    if (!r.post.empty()) {
        const Ref<CFStringRef> type_key = text("Content-Type"), type = text("application/json");
        const Ref<CFDataRef> body(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(r.post.data()), CFIndex(r.post.size())));
        CFHTTPMessageSetHeaderFieldValue(request.v, type_key.v, type.v);
        CFHTTPMessageSetBody(request.v, body.v);
    }
    const Ref<CFReadStreamRef> stream(CFReadStreamCreateForHTTPRequest(nullptr, request.v));
    if (!stream.v) return end(kLost);
    CFReadStreamSetProperty(stream.v, kCFStreamPropertyHTTPShouldAutoredirect, kCFBooleanTrue);
    CFReadStreamSetProperty(stream.v, kCFStreamPropertyHTTPAttemptPersistentConnection, kCFBooleanTrue);
    if (!CFReadStreamOpen(stream.v)) return end(kLost);
    std::vector<u8> piece(64 * 1024);
    std::string why;
    bool begun = false;
    auto last = Clock::now();
    const auto begin = [&] {
        if (begun) return;
        const Ref<CFTypeRef> answer(CFReadStreamCopyProperty(stream.v, kCFStreamPropertyHTTPResponseHeader));
        if (!answer.v) return;
        const auto message = CFHTTPMessageRef(const_cast<void*>(answer.v));
        const std::string length = header(message, "Content-Length");
        out.cursor = header(message, "x-gtmods-next-cursor");
        receiver.start(int(CFHTTPMessageGetResponseStatusCode(message)), length.empty() ? -1 : std::strtoll(length.c_str(), nullptr, 10));
        begun = true;
    };
    while (!receiver.stop()) {
        const CFStreamStatus state = CFReadStreamGetStatus(stream.v);
        if (state == kCFStreamStatusError) {
            why = begun ? "The connection was lost." : kLost;
            break;
        }
        if (CFReadStreamHasBytesAvailable(stream.v)) {
            begin();
            const CFIndex got = CFReadStreamRead(stream.v, piece.data(), CFIndex(piece.size()));
            if (got > 0 && !receiver.piece(piece.data(), size_t(got))) break;
            if (got == 0) break;
            last = Clock::now();
            continue; // (an error: seen at the top)
        }
        if (state == kCFStreamStatusAtEnd) {
            begin();
            break;
        }
        if (Clock::now() - last > std::chrono::seconds(kStallSeconds)) {
            why = "The site stopped answering.";
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CFReadStreamClose(stream.v);
    receiver.finish(why);
    return out;
}

} // namespace gt4r::http

#endif
