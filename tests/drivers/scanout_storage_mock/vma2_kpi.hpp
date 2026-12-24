// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pectin {
struct IOBufferMemoryDescriptor {};
struct IOMemoryDescriptor;
struct OSObject;
using IOOptionBits = uint32_t;
using IOByteCount = uint64_t;
inline constexpr size_t kHostPageSize = 16384;
inline constexpr IOOptionBits kIODirectionInOut = 3;
inline constexpr int kIOReturnSuccess = 0;

IOBufferMemoryDescriptor *kpi_IOBufferMemoryDescriptor_withOptions(IOOptionBits, size_t, size_t);
int kpi_IOGeneralMemoryDescriptor_prepare(IOMemoryDescriptor *, IOOptionBits);
uint64_t kpi_IOGeneralMemoryDescriptor_getPhysicalSegment(
    IOMemoryDescriptor *, IOByteCount, IOByteCount *, IOOptionBits);
void *kpi_IOBufferMemoryDescriptor_getBytesNoCopy(IOBufferMemoryDescriptor *);
void mem_zero(void *, size_t);
int kpi_IOGeneralMemoryDescriptor_complete(IOMemoryDescriptor *, IOOptionBits);
void kpi_OSObject_release(const OSObject *);
} // namespace pectin
