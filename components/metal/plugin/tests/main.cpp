#include <cstring>
#include "hakios-metal/device_profile.hpp"

#include "test.hpp"

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--a640") == 0) {
        if (!hakios::metal::a6xx::selectProfile(0x06040001)) return 1;
        argv[1] = argc > 2 ? argv[2] : const_cast<char*>("runtime_profile_");
    }
    int ran = 0;
    for (const test::Case& c : test::cases()) {
        if (argc > 1 && strstr(c.name, argv[1]) == nullptr) {
            continue;
        }
        int before = test::failures();
        c.run();
        std::printf("%s %s\n", test::failures() == before ? "ok  " : "FAIL", c.name);
        std::fflush(stdout);
        ran++;
    }
    std::printf("%d tests, %d failed checks\n", ran, test::failures());
    return test::failures() == 0 ? 0 : 1;
}
