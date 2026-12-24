// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
namespace pectin::bootdev {
inline const char *hdmi_audio_route(uint32_t port, uint32_t &request) {
    request = port ? 17 : 10;
    return "host";
}
}
