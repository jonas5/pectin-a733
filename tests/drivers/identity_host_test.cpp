#include "vma2_kpi.hpp"
#include "vmm_identity.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

static const char *process;
static unsigned defaults;

extern "C" void kpi_proc_selfname(char *name, int size) {
    snprintf(name, static_cast<size_t>(size), "%s", process);
}
extern "C" bool kpi_PE_get_default(const char *name, void *value, unsigned size) {
    assert(!strcmp(name, "vmm-present") && size == sizeof defaults);
    memcpy(value, &defaults, size);
    return true;
}
extern "C" int kpi_sysctl_handle_int(void *, void *value, int, void *) {
    return *static_cast<int *>(value);
}
extern "C" int pectin_hv_vmm_present_hook(void *, void *, int, void *);

static int present(const char *name) {
    process = name;
    return pectin_hv_vmm_present_hook(nullptr, nullptr, 0, nullptr);
}

int main() {
    defaults = 1;
    assert(!present("WindowServer"));
    assert(present("bluetoothd"));
    // Only exact names match.
    const char *others[] = {"", "W", "WindowServe", "WindowServer2", "windowserver", "Finder"};
    for (auto *name : others) assert(present(name));
    pectin::vmm_identity::enable_bluetooth();
    assert(!present("bluetoothd") && !present("WindowServer") && present("bluetoothuserd"));
    defaults = 0;
    assert(!present("Finder"));
    puts("PASS virtual machine identity by process");
}
