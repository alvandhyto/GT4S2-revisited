#include "gt4r/store/http.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace gt4r::http {

bool allowed(const std::string& url) {
    if (url.size() > 2000 || std::any_of(url.begin(), url.end(), [](char c) { return u8(c) <= ' ' || u8(c) >= 0x7F; })) return false;
    if (url.rfind("https://", 0) == 0) return url.size() > 8 && url.find('@') == std::string::npos;
    constexpr std::string_view kHere = "http://127.0.0.1:";
    if (url.rfind(kHere, 0) != 0) return false;
    size_t at = kHere.size();
    while (at < url.size() && url[at] >= '0' && url[at] <= '9') ++at;
    return at > kHere.size() && (at == url.size() || url[at] == '/');
}

Response get_text(Client& client, const std::string& url, u64 limit, std::string& out, const std::function<bool()>& stop) {
    return post_json(client, url, {}, limit, out, stop);
}

Response post_json(Client& client, const std::string& url, std::string json, u64 limit, std::string& out, const std::function<bool()>& stop) {
    out.clear();
    Request r;
    r.url = url, r.post = std::move(json), r.limit = limit, r.stop = stop;
    r.sink = [&out](ByteSpan b) { return out.append(reinterpret_cast<const char*>(b.data()), b.size()), true; };
    return client.ask(r);
}

namespace detail {

void Receiver::start(int status, s64 length) {
    out_.status = status, length_ = length, good_ = status == 200 || status == 206;
    if (good_ && r_.begins) r_.begins(status, length);
}

bool Receiver::stop() {
    if (!out_.stopped && r_.stop && r_.stop()) out_.stopped = true;
    return out_.stopped;
}

bool Receiver::piece(const void* data, size_t n) {
    if (stop()) return false;
    if (!good_) {
        const size_t room = 4096 - std::min<size_t>(out_.body.size(), 4096);
        out_.body.append(static_cast<const char*>(data), std::min(room, n));
        return out_.body.size() < 4096;
    }
    got_ += n;
    if (got_ > r_.limit) return too_long_ = true, false;
    if (r_.sink && !r_.sink(ByteSpan(static_cast<const u8*>(data), n))) return out_.stopped = true, false;
    return true;
}

void Receiver::finish(const std::string& failure) {
    if (out_.stopped) out_.error = "stopped";
    else if (too_long_) out_.error = "The site's answer is longer than it should be.";
    else if (out_.status && !good_) out_.error.clear(); // (its status says enough)
    else if (!failure.empty()) out_.error = failure;
    else if (!out_.status) out_.error = "The site did not answer.";
    else if (length_ >= 0 && got_ < u64(length_)) out_.error = "The connection was lost.";
}

bool Receiver::header(std::string_view line, const char* name, std::string& value) {
    const std::string_view want = name;
    if (line.size() <= want.size() || line[want.size()] != ':') return false;
    for (size_t i = 0; i < want.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(line[i])) != want[i]) return false;
    line.remove_prefix(want.size() + 1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    while (!line.empty() && u8(line.back()) <= ' ') line.remove_suffix(1);
    value = std::string(line);
    return true;
}

} // namespace detail

} // namespace gt4r::http
