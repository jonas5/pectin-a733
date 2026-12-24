#pragma once
#include <stdint.h>
#include "jobs.h"

namespace pectin::v3d {

enum class JobOutcome : uint8_t { Pending, Succeeded, Failed, Cancelled, Expired };
// Why a job failed on the GPU, as PECTIN_QUEUE_FAULT reports it.
enum class JobFault : uint8_t { None = PECTIN_FAULT_NONE, Timeout = PECTIN_FAULT_TIMEOUT,
                                PageFault = PECTIN_FAULT_PAGE, OutOfMemory = PECTIN_FAULT_MEMORY,
                                Other = PECTIN_FAULT_OTHER };

// The worker retires jobs in sequence under the queue lock. Only exceptions
// need storage. Successful frames never evict a failure, even in a long run.
template<unsigned Capacity>
struct CompletionHistory {
    static_assert(Capacity > 0);
    uint64_t completed, expiredThrough;
    struct Exception {
        uint64_t sequence;
        JobOutcome outcome;
        JobFault fault;
    } exceptions[Capacity];
    unsigned next;

    void retire(uint64_t seq, bool ok, bool cancelled, JobFault fault = JobFault::Other) noexcept {
        completed = seq;
        if (ok && !cancelled) return;
        expiredThrough = exceptions[next].sequence;
        exceptions[next] = {seq, cancelled ? JobOutcome::Cancelled : JobOutcome::Failed,
                            cancelled ? JobFault::None : fault};
        next = (next + 1) % Capacity;
    }

    JobOutcome result(uint64_t seq) const noexcept {
        if (seq > completed) return JobOutcome::Pending;
        if (!seq) return JobOutcome::Succeeded; // empty fence
        if (seq <= expiredThrough) return JobOutcome::Expired;
        const auto *entry = find(seq);
        return entry ? entry->outcome : JobOutcome::Succeeded;
    }

    JobFault fault(uint64_t seq) const noexcept {
        const auto *entry = seq && seq <= completed && seq > expiredThrough ? find(seq) : nullptr;
        return entry ? entry->fault : JobFault::None;
    }

  private:
    const Exception *find(uint64_t seq) const noexcept {
        unsigned i = next;
        do {
            i = i ? i - 1 : Capacity - 1;
            const auto &entry = exceptions[i];
            if (entry.sequence < seq) break;
            if (entry.sequence == seq) return &entry;
        } while (i != next);
        return nullptr;
    }
};

} // namespace pectin::v3d
