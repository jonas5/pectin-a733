// IONVRAMController that keeps the bank in memory, like AppleVirtIONVRAM
// without its host device: the bank lives until the next restart.
#include "nvram_controller.hpp"
#include "nvstore_ean.hpp"
#include "platform.hpp"

namespace pectin::nvram {
namespace {

static_assert(in_bank(0, 0x4000, 0x4000) && in_bank(0x3fff, 1, 0x4000));
static_assert(!in_bank(0, 0, 0x4000) && !in_bank(0x4000, 1, 0x4000) && !in_bank(1, ~0ull, 0x4000));

constexpr char name[] = "PectinNVRAM";
constexpr uint32_t object_bytes = 512;
CustomMetaClass metadata{};
IOService *service{};
IOLock *lock{};
uint8_t *bank{};
uint32_t bank_size{};

IOReturn read(void *, uint64_t offset, uint8_t *buffer, uint64_t length) noexcept {
    if (!buffer || !in_bank(offset, length, bank_size)) return kIOReturnBadArgument;
    platform::ScopedIoLock guard(lock);
    mem_copy(buffer, bank + offset, length);
    return kIOReturnSuccess;
}

IOReturn write(void *, uint64_t offset, uint8_t *buffer, uint64_t length) noexcept {
    if (!buffer || !in_bank(offset, length, bank_size)) return kIOReturnBadArgument;
    platform::ScopedIoLock guard(lock);
    mem_copy(bank + offset, buffer, length);
    return kIOReturnSuccess;
}

constexpr uint32_t kNvramStoreKey = 0x4E56524Du; /* 'NVRM' */

IOReturn sync(void *) noexcept {
    if (!bank || !bank_size || !nvstore::is_persistent()) return kIOReturnSuccess;
    uint8_t *copy = static_cast<uint8_t *>(kpi_IOMallocData(bank_size));
    if (!copy) return kIOReturnNoMemory;
    {
        platform::ScopedIoLock guard(lock);
        mem_copy(copy, bank, bank_size);
    }
    const IOReturn rc = pectin_nv_ean_write(nullptr, kNvramStoreKey, copy, bank_size);
    kpi_IOFreeData(copy, bank_size);
    return rc == kIOReturnSuccess ? kIOReturnSuccess : kIOReturnSuccess;
}

uint32_t chosen_u32(IORegistryEntry *chosen, const char *key) noexcept {
    uint32_t value = 0;
    auto *prop = kpi_IORegistryEntry_copyProperty(chosen, key);
    if (!prop) return 0;
    if (kpi_OSMetaClassBase_metaCast(prop, "OSData")) {
        const auto *data = reinterpret_cast<const OSData *>(prop);
        if (kpi_OSData_getLength(data) == sizeof value)
            mem_copy(&value, kpi_OSData_getBytesNoCopy(data), sizeof value);
    }
    kpi_OSObject_release(prop);
    return value;
}

// pack.py gives the controller the bank it also hands macOS as
// nvram-proxy-data, which macOS removes from /chosen once it has read it.
const char *load_bank() noexcept {
    IORegistryEntry *chosen = kpi_IOBSDRegistryEntryForDeviceTree("/chosen");
    if (!chosen) return "IODeviceTree:/chosen not found";
    const char *why = nullptr;
    const uint32_t size = chosen_u32(chosen, "nvram-bank-size");
    auto *prop = kpi_IORegistryEntry_copyProperty(chosen, "pectin-nvram-bank");
    kpi_OSObject_release(reinterpret_cast<const OSObject *>(chosen));
    if (!prop) return "no /chosen pectin-nvram-bank";
    const auto *data = kpi_OSMetaClassBase_metaCast(prop, "OSData")
                           ? reinterpret_cast<const OSData *>(prop) : nullptr;
    if (!data || size == 0 || kpi_OSData_getLength(data) != size) {
        why = "/chosen pectin-nvram-bank does not match nvram-bank-size";
    } else if (!(bank = static_cast<uint8_t *>(kpi_IOMallocData(size)))) {
        why = "out of memory";
    } else {
        mem_copy(bank, kpi_OSData_getBytesNoCopy(data), size);
        bank_size = size;
    }
    kpi_OSObject_release(prop);
    return why;
}

IOService *attach_controller(IOService *provider) noexcept {
    void *module = kpi_OSMetaClass_preModLoad("com.apple.driver.FairPlayIOKit");
    const auto ok = metadata.init(name, &kpi_gMetaClass_IONVRAMController, object_bytes,
                                  [](const OSMetaClass *) -> OSObject * { return nullptr; });
    if (module) kpi_OSMetaClass_postModLoad(module);
    if (!ok) return nullptr;

    auto *methods = clone_vtable(kpi_vtable_IONVRAMController, kpi::kVtableSlotsIONVRAMController);
    if (!methods) return nullptr;
    auto no_destroy = +[](void *) noexcept {};
    set_vslot(methods, kpi::kSlotDtorD0, no_destroy);
    set_vslot(methods, kpi::kSlotDtorD1, no_destroy);
    set_vslot(methods, kpi::kSlotGetMetaClass, +[](const void *) noexcept -> const OSMetaClass * {
        return metadata.as_meta();
    });
    set_vslot(methods, kpi::kSlotNvramSync, sync);
    set_vslot(methods, kpi::kSlotNvramRead, read);
    set_vslot(methods, kpi::kSlotNvramWrite, write);

    auto *instance = static_cast<IOService *>(kpi_IOMallocData(object_bytes));
    if (!instance) return nullptr;
    mem_zero(instance, object_bytes);
    kpi_IONVRAMController_ctor(instance, metadata.as_meta());
    install_vptr(instance, methods);
    kpi_OSMetaClass_instanceConstructed(metadata.as_meta());
    if (kpi_IOService_init(instance, nullptr) && kpi_IOService_attach(instance, provider))
        return instance;
    kpi_IOFreeData(instance, object_bytes);
    return nullptr;
}

} // namespace

// IONVRAMController::registerService hands the controller to IODTNVRAM and
// then publishes IONVRAM.
bool register_controller() noexcept {
    if (service) return true;
    if (const char *why = load_bank()) {
        klog("[pectin:nvram] no controller: %s\n", why);
        return false;
    }
    auto *resources = kpi_IOService_getResourceService();
    if (!resources || !(lock = kpi_IOLockAlloc())) return false;
    auto *instance = attach_controller(resources);
    if (!instance) {
        klog("[pectin:nvram] no controller: could not create it\n");
        return false;
    }
    kpi_IORegistryEntry_setName(instance, name, nullptr);
    kpi_IORegistryEntry_setPropStr(instance, "IOClass", name);
    kpi_IOService_start(instance, resources);
    service = instance;
    kpi_IONVRAMController_registerService(instance, 0);
    klog("[pectin:nvram] controller registered, %u byte bank in memory\n", bank_size);
    return true;
}

} // namespace pectin::nvram
