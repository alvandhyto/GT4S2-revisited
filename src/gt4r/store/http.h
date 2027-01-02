#pragma once

// A page or a file of the web over HTTPS, for the mod store. The system's own library does it, so the certificates checked are the
// ones the system trusts, and they stay up to date without us: libcurl on Linux and macOS (loaded when first used), WinHTTP on
// Windows, CFNetwork on iOS, HttpsURLConnection on Android. Nothing here turns the checks off.
//
// A call blocks its thread: src/gt4r/store/worker.h has the threads.

#include "gt4r/base/types.h"

#include <functional>
#include <memory>
#include <string>

namespace gt4r::http {

struct Request {
    std::string url;
    std::string post;                     // a JSON text to send (POST); "": nothing is, the page is asked for (GET)
    u64 from = 0;                         // the first byte wanted (a download going on: the answer is 206, or 200 with all of it)
    u64 limit = 0;                        // the most bytes taken of the body
    std::function<bool()> stop;           // asked often; true: give up
    std::function<bool(ByteSpan)> sink;   // the body of a 200 or 206, piece by piece; false: give up
    std::function<void(int, s64)> begins; // before the first piece: the status and the body's length (-1 unknown)
};

struct Response {
    int status = 0;     // 0: there was no answer, `error` says why
    std::string error;  // for the player; set too when the body ended early
    std::string body;   // the body's start for another status than 200 and 206
    std::string cursor; // x-gtmods-next-cursor
    bool stopped = false; // by `stop` or `sink`
    bool ok() const { return error.empty() && (status == 200 || status == 206); }
};

// Whether a URL may be asked: https, or http on this very machine (a test's server).
bool allowed(const std::string& url);

// Keeps its connection from one call to the next; for one thread.
class Client {
public:
    Client();
    ~Client();
    Client(const Client&) = delete;
    Response ask(const Request& r);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A body of at most `limit` bytes as one text.
Response post_json(Client& client, const std::string& url, std::string json, u64 limit, std::string& out, const std::function<bool()>& stop);
Response get_text(Client& client, const std::string& url, u64 limit, std::string& out, const std::function<bool()>& stop);

inline constexpr int kConnectSeconds = 20, kStallSeconds = 30;
inline constexpr const char* kUserAgent = "GT4R mod store";

namespace detail {
// What every system's part does with what arrives.
class Receiver {
public:
    Receiver(const Request& r, Response& out) : r_(r), out_(out) {}
    void start(int status, s64 length);
    bool piece(const void* data, size_t n); // false: stop
    bool stop();
    void finish(const std::string& failure); // "" when the body came to its end
    static bool header(std::string_view line, const char* name, std::string& value); // "Name: value"

private:
    const Request& r_;
    Response& out_;
    u64 got_ = 0;
    s64 length_ = -1;
    bool good_ = false, too_long_ = false;
};
} // namespace detail

} // namespace gt4r::http
