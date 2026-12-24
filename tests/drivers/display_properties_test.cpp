#include "display_properties.hpp"

#include <cassert>
#include <cstring>
#include <initializer_list>

namespace d = pectin::mbox::display_properties;
namespace p = property_pair;
constexpr uint32_t reply = 0x80000000u;
constexpr uint32_t sentinel = 0xccccccccu;

int main() {
    for (unsigned id = 0; id < 32; ++id)
        assert(d::clock(id) == (id == 13 || id == 14 || id == 16));

    for (unsigned id : {13u, 14u, 16u}) {
        for (auto tag : {p::get_clock_rate, p::get_max_rate, p::set_clock_rate, p::set_clock_state}) {
            const bool rate = tag == p::set_clock_rate;
            const bool state = tag == p::set_clock_state;
            const uint32_t requested = rate ? 148500000u : state ? 1u : 0u;
            for (unsigned fault = 0; fault <= 14; ++fault) {
                unsigned calls = 0;
                uint32_t actual = sentinel;
                auto send = [&](uint32_t *w, uint32_t n) {
                    ++calls;
                    assert(n == (rate ? 9u : 8u) && w[0] == 4u * n && !w[1] && w[2] == tag);
                    assert(w[3] == (rate ? 12u : 8u) && w[4] == (rate ? 12u : state ? 8u : 4u));
                    assert(w[5] == id && w[6] == requested && !w[n-1]);
                    if (rate) assert(w[7] == 1u);
                    w[1] = reply;
                    w[4] = reply | 8u;
                    w[6] = state ? 1u : rate ? requested : 648000000u;
                    switch (fault) {
                        case 1: return false;
                        case 2: w[0] -= 4; break;
                        case 3: w[1] |= 1; break;
                        case 4: ++w[2]; break;
                        case 5: --w[3]; break;
                        case 6: w[4] = 8; break;
                        case 7: --w[4]; break;
                        case 8: w[5] = 0; break;
                        case 9: ++w[5]; break;
                        case 10: w[n-1] = 1; break;
                        case 11: w[6] = 0; break;
                        case 12: w[6] = state ? 3u : 148499999u; break;
                        case 13: w[4] = reply | 20u; break;
                        case 14: w[6] = state ? 0x80000001u : 120000000u; break;
                    }
                    return true;
                };
                const bool ok = rate ? d::set_rate(send, id, requested, 1, &actual)
                                    : state ? d::set_state(send, id, requested)
                                            : tag == p::get_clock_rate ? d::configured(send, id, &actual)
                                            : d::maximum(send, id, &actual);
                assert(calls == 1 && ok == (!fault || fault > 12 || (fault == 12 && !state)));
                if (!ok || state) assert(actual == sentinel);
                else assert(actual == (fault == 12 ? 148499999u : fault == 14 ? 120000000u :
                                       rate ? requested : 648000000u));
            }
        }
    }

    auto off = [](uint32_t *w, uint32_t n) {
        assert(n == 8u && !w[6]);
        w[1] = reply;
        w[4] = reply | 8u;
        return true;
    };
    assert(d::set_state(off, 13, 0));
    for (unsigned block : {0u, 1u, 255u}) {
        for (unsigned length = 0; length <= 140; ++length) {
            for (unsigned fault = 0; fault < 9; ++fault) {
                uint8_t bytes[128];
                std::memset(bytes, 0xca, sizeof bytes);
                unsigned calls = 0;
                auto send = [&](uint32_t *w, uint32_t n) {
                    ++calls;
                    assert(n == 40 && w[0] == 160 && w[1] == 0 && w[2] == p::get_edid_block);
                    assert(w[3] == 136 && w[4] == 4 && w[5] == block && w[6] == 0 && !w[39]);
                    w[1] = reply;
                    w[4] = reply | length;
                    auto *payload = reinterpret_cast<uint8_t *>(w+7);
                    for (unsigned i = 0; i < 128; ++i) payload[i] = i;
                    switch (fault) {
                        case 1: return false;
                        case 2: ++w[5]; break;
                        case 3: ++w[6]; break;
                        case 4: ++w[2]; break;
                        case 5: ++w[39]; break;
                        case 6: --w[3]; break;
                        case 7: w[1] |= 1; break;
                        case 8: w[4] = length; break;
                    }
                    return true;
                };
                assert(!d::edid(send, block, nullptr) && calls == 0);
                const bool ok = d::edid(send, block, bytes);
                assert(calls == 1 && ok == (!fault && length >= 136));
                for (unsigned i = 0; i < 128; ++i) assert(bytes[i] == (ok ? i : 0xca));
            }
        }
    }
}
