#include <sunward/sdk/sdk.h>
#include <cstdint>
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "SDK controls: " #x "\
"; return 1; } } while (0)
int main() {
    sunward::sdk::VisibilityToggle toggle;
    CHECK(toggle.visible());
    CHECK(!toggle.update(true, true));
    CHECK(!toggle.update(true, false));
    CHECK(toggle.update(true, true) && !toggle.visible());
    CHECK(!toggle.update(true, true));
    CHECK(!toggle.update(false, false));
    CHECK(!toggle.update(true, true) && !toggle.visible());
    CHECK(!toggle.update(true, false));
    CHECK(toggle.update(true, true) && toggle.visible());
    sunward::sdk::RevealAnimation animation;
    animation.reset(false, 100);
    animation.set_target(true, 100);
    CHECK(animation.sample(200) == 0.5);
    animation.set_target(false, 200);
    CHECK(animation.progress() == 0.5);
    CHECK(animation.sample(300) == 0.0 && !animation.active());
    animation.configure(0);
    animation.set_target(true, 300);
    CHECK(animation.progress() == 1.0 && !animation.active());
    CHECK(static_cast<unsigned>(sunward::sdk::RevealStyle::unfold) == 0);
    CHECK(static_cast<unsigned>(sunward::sdk::RevealStyle::fade) == 1);
    std::cout << "public SDK controls PASS\
";
    return 0;
}
