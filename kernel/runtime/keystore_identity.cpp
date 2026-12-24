/* Runtime board identity & UID0 key initialization (see keystore_identity.hpp). */

#include "keystore_identity.hpp"

#include "eth_rp1_macb.hpp"
#include "vc_mailbox.hpp"
#include "vma2_kpi.hpp"

namespace pectin::keystore {

namespace {

BoardKeys g_keys{};
bool g_initialized = false;

}  // namespace

const BoardKeys &init() noexcept {
    if (g_initialized) return g_keys;

    HardwareInputs in{};
    const bool mbox_ok = mbox::prepare();
    if (mbox_ok) {
        in.has_mac = mbox::get_board_mac(in.mac);
        (void)mbox::get_board_rev(&in.board_rev);
        in.has_serial = mbox::get_board_serial(&in.serial);
        in.has_otp_key = mbox::get_otp_private_key(in.otp_key);
    }
    if (!in.has_mac) {
        in.has_mac = eth::get_mac_address(in.mac);
    }

    const bool ok = derive_keys(in, g_keys);
    wipe_bytes(&in, sizeof(in));
    g_initialized = true;

    if (ok) {
        klog("[pectin:keystore] board identity ready (uid=%s rev=0x%08x serial=%s)\n",
             uid_source_name(g_keys.source), g_keys.board_rev, g_keys.has_serial ? "ok" : "absent");
    } else {
        klog("[pectin:keystore] board identity unavailable: UID0 disabled, keystore volatile\n");
    }
    return g_keys;
}

const BoardKeys &current() noexcept {
    return g_initialized ? g_keys : init();
}

}  // namespace pectin::keystore
