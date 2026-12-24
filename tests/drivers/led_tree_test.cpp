#include "led_tree.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace pectin;

// Each argument is <tree>:<expected>, the expectation as valid,pin,low,trigger,start.
int main(int argc, char **argv) {
    assert(argc > 1);
    for (int i = 1; i < argc; ++i) {
        char *expected = strrchr(argv[i], ':');
        assert(expected);
        *expected++ = 0;
        auto *f = fopen(argv[i], "rb");
        assert(f);
        std::vector<uint8_t> bytes(1 << 20);
        const auto size = static_cast<uint32_t>(fread(bytes.data(), 1, bytes.size(), f));
        fclose(f);
        const auto c = led::discover({bytes.data(), size});
        char got[32];
        snprintf(got, sizeof got, "%d,%u,%d,%u,%u", c.valid, c.pin, c.active_low, unsigned(c.trigger),
                 unsigned(c.start));
        if (strcmp(got, expected)) {
            fprintf(stderr, "%s: got %s, expected %s\n", argv[i], got, expected);
            return 1;
        }
    }
    puts("PASS ACT LED wiring, polarity, trigger and default state from the firmware tree");
}
