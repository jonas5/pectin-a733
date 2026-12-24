#include "vmm_identity.hpp"
#include "vma2_kpi.hpp"

namespace pectin::vmm_identity {
namespace {
bool g_bluetooth = false;
}

void enable_bluetooth() noexcept {
    __atomic_store_n(&g_bluetooth, true, __ATOMIC_RELEASE);
}

}  // namespace pectin::vmm_identity

/* Replaces sysctl_hv_vmm_present (kern.hv_vmm_present). kernel/interfaces/build.py
 * branches here from the first instruction of Apple's handler. */
extern "C" int pectin_hv_vmm_present_hook(void *oidp, void *, int, void *req) {
    using namespace pectin;
    char process[32];
    mem_zero(process, sizeof(process));
    kpi_proc_selfname(process, static_cast<int>(sizeof(process)));
    int present = 0;
    if (!vmm_identity::native(process, __atomic_load_n(&vmm_identity::g_bluetooth, __ATOMIC_ACQUIRE))) {
        uint32_t value = 0u;
        (void)kpi_PE_get_default("vmm-present", &value, sizeof(value));
        present = value != 0u;
    }
    return kpi_sysctl_handle_int(oidp, &present, 0, req);
}
