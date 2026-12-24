#pragma once
#include <stdint.h>

// FlagM instructions that flag_sites.h could not remove, by physical address, so that each is analyzed
// once. The driver allocates the table. The EL1 shim fills it, and fast_path.S emulates what it finds
// there. An outdated entry only means that its instruction is emulated.
#define KEPT_SITES 16384u
static inline unsigned kept_slot(uint64_t pa) { return (unsigned)(pa >> 2 ^ pa >> 16) & (KEPT_SITES - 1u); }
