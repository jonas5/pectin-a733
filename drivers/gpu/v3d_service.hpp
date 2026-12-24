#pragma once
/* PectinV3DAccelerator (IOService) + IOAccelV3DUserClient (IOUserClient). */

#include <stdint.h>

namespace pectin::v3d_svc {

bool register_service() noexcept;
void update_perf_stats() noexcept;
void account_gpu_time(uintptr_t owner, uint64_t busy_us) noexcept;

}  // namespace pectin::v3d_svc
