// The mod store's HTTPS on Android: HttpsURLConnection through the activity (GT4Activity.storeOpen and the rest; store/http.h).

#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_ANDROID)

#include "gt4r/store/http.h"

#include "platform/android_activity.h"

#include <cstdlib>
#include <vector>

namespace gt4r::http {

namespace {

using gt3r::platform::with_activity_method;

int open(const std::string& url, u64 from, const std::string& post) {
    return with_activity_method("storeOpen", "(Ljava/lang/String;Ljava/lang/String;JIILjava/lang/String;)I", [&](JNIEnv* env, jobject act, jmethodID m) {
        jstring u = env->NewStringUTF(url.c_str()), a = env->NewStringUTF(kUserAgent), p = env->NewStringUTF(post.c_str());
        const int id = env->CallIntMethod(act, m, u, a, jlong(from), jint(kConnectSeconds * 1000), jint(kStallSeconds * 1000), p);
        env->DeleteLocalRef(p), env->DeleteLocalRef(a), env->DeleteLocalRef(u);
        return id;
    });
}
std::string word(const char* name, int id) {
    return with_activity_method(name, "(I)Ljava/lang/String;", [&](JNIEnv* env, jobject act, jmethodID m) {
        return gt3r::platform::take_java_string(env, static_cast<jstring>(env->CallObjectMethod(act, m, jint(id))));
    });
}
void close(int id) {
    with_activity_method("storeClose", "(I)Z", [&](JNIEnv* env, jobject act, jmethodID m) { return bool(env->CallBooleanMethod(act, m, jint(id))); });
}
// The next piece; false at the body's end or an error (storeError).
bool read(int id, std::vector<u8>& out) {
    return with_activity_method("storeRead", "(I)[B", [&](JNIEnv* env, jobject act, jmethodID m) {
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(act, m, jint(id)));
        if (env->ExceptionCheck()) env->ExceptionClear(), a = nullptr;
        if (!a) return false;
        out.resize(size_t(env->GetArrayLength(a)));
        env->GetByteArrayRegion(a, 0, jsize(out.size()), reinterpret_cast<jbyte*>(out.data()));
        env->DeleteLocalRef(a);
        return true;
    });
}

} // namespace

struct Client::Impl {};
Client::Client() = default;
Client::~Client() = default;

Response Client::ask(const Request& r) {
    Response out;
    if (!allowed(r.url)) return out.error = "Not an address of the store.", out;
    detail::Receiver receiver(r, out);
    const int id = open(r.url, r.from, r.post); // (waits for the answer's headers)
    // "status length cursor", or "" and the error
    const std::string head = word("storeHead", id);
    if (!head.empty()) {
        char* end = nullptr;
        const int status = int(std::strtol(head.c_str(), &end, 10));
        const s64 length = std::strtoll(end, &end, 10);
        if (*end == ' ') out.cursor = end + 1;
        receiver.start(status, length);
        std::vector<u8> piece;
        while (!receiver.stop() && read(id, piece))
            if (!receiver.piece(piece.data(), piece.size())) break;
    }
    const std::string error = word("storeError", id);
    close(id);
    receiver.finish(error);
    return out;
}

} // namespace gt4r::http

#endif
