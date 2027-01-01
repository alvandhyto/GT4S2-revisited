#include "gt4r/store/votes.h"

#include "gt4r/store/catalog.h"

#include "base/sha256.h"
#include "formats/json.h"

#include <random>

namespace gt4r::store {

using gt3r::json::Value;

Votes read_votes(std::string_view json) {
    Votes out;
    try {
        const Value v = Value::parse(json);
        if (!good_sha256(v["secret"].string())) return out;
        out.secret = v["secret"].string();
        for (const Value& g : v["votes"].items())
            if (const int stars = g["stars"].integer(); stars >= 1 && stars <= 5 && good_slug(g["mod"].string())) out.given[g["mod"].string()] = stars;
    } catch (const std::exception&) {
    }
    return out;
}

std::string write_votes(const Votes& v) {
    Value out = Value::empty_object(), list;
    for (const auto& [slug, stars] : v.given) {
        Value g = Value::empty_object();
        g.set("mod", Value::of_string(slug)), g.set("stars", Value::of_number(stars));
        list.push(std::move(g));
    }
    out.set("secret", Value::of_string(v.secret));
    if (!v.given.empty()) out.set("votes", std::move(list));
    return out.dump() + "\n";
}

std::string new_secret() {
    std::random_device random;
    std::string out;
    for (int i = 0; i < 64; ++i) out += "0123456789abcdef"[random() & 15];
    return out;
}

std::string voter_key(const std::string& secret, std::string_view slug) {
    const std::string text = "gt4r mod vote\n" + secret + "\n" + std::string(slug);
    return gt3r::sha256_hex(ByteSpan(reinterpret_cast<const u8*>(text.data()), text.size()));
}

} // namespace gt4r::store
