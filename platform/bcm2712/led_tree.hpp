#pragma once
#include "firmware_tree.hpp"

// The ACT LED as the firmware tree describes it. config.txt reaches it
// through act_led_trigger, act_led_activelow and act_led_gpio.
namespace pectin::led {

enum class Trigger : uint8_t { none, on, sd, heartbeat, timer, other };
enum class Start : uint8_t { off, on, keep };

struct Config {
    bool valid, active_low;
    uint8_t pin;
    Trigger trigger;
    Start start;
};

// Only a pin on bank 0 of the always-on controller, where the board wires it.
inline Config discover(firmware::Tree t) noexcept {
    using firmware::text;
    using firmware::load_be32;
    constexpr auto node = "/leds/led-act";
    constexpr auto bank = "/soc@107c000000/gpio@7d517c00";
    Config c{};
    const auto gpios = t.get(node, "gpios");
    const auto widths = t.get(bank, "brcm,gpio-bank-widths");
    if (!text(t.get("/leds", "compatible"), "gpio-leds") || !t.enabled(node) || gpios.size != 12 ||
        !t.enabled(bank) || !text(t.get(bank, "compatible"), "brcm,brcmstb-gpio") || !t.ph(bank) ||
        widths.size < 4)
        return c;
    const uint32_t phandle = load_be32(gpios.bytes), pin = load_be32(gpios.bytes + 4),
                   flags = load_be32(gpios.bytes + 8);
    if (phandle != t.ph(bank) || pin >= load_be32(widths.bytes) || pin >= 32 || (flags & ~1u)) return c;
    c.pin = static_cast<uint8_t>(pin);
    c.active_low = flags & 1u;

    const auto trigger = t.get(node, "linux,default-trigger");
    if (!trigger.bytes || text(trigger, "none")) c.trigger = Trigger::none;
    else if (text(trigger, "default-on")) c.trigger = Trigger::on;
    else if (text(trigger, "mmc0")) c.trigger = Trigger::sd; // the aliases' mmc0 is the SD slot
    else if (text(trigger, "heartbeat")) c.trigger = Trigger::heartbeat;
    else if (text(trigger, "timer")) c.trigger = Trigger::timer;
    else c.trigger = Trigger::other;

    const auto state = t.get(node, "default-state");
    c.start = text(state, "on") ? Start::on : text(state, "keep") ? Start::keep : Start::off;
    c.valid = text(t.get("/aliases", "mmc0"), "/soc@107c000000/mmc@fff000") || c.trigger != Trigger::sd;
    return c;
}
} // namespace pectin::led
