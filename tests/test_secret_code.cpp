// The R-Spec Menu's button code (menu/secret_code.h).

#include "gt4r/menu/secret_code.h"
#include "test_framework.h"

using namespace gt4r::menu;

namespace {
bool enter(SecretCode& code, std::initializer_list<Key> keys) {
    bool last = false;
    for (const Key k : keys) last = code.press(k);
    return last;
}
} // namespace

TEST(menu_secret_code) {
    using K = Key;
    SecretCode code;
    CHECK(enter(code, {K::Up, K::Up, K::Down, K::Down, K::Left, K::Right, K::Left, K::Right, K::Start}));
    CHECK(!code.press(K::Start)); // (from the beginning again)
    CHECK(enter(code, {K::Up, K::Up, K::Up, K::Down, K::Down, K::Left, K::Right, K::Left, K::Right, K::Start})); // one Up too many
    CHECK(!enter(code, {K::Up, K::Up, K::Down, K::Accept, K::Down, K::Left, K::Right, K::Left, K::Right, K::Start}));
    enter(code, {K::Up, K::Up, K::Down, K::Down});
    code.reset();
    CHECK(!enter(code, {K::Left, K::Right, K::Left, K::Right, K::Start}));
}
