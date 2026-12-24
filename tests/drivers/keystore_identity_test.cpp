#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "keystore_identity.hpp"

using namespace pectin::keystore;

static void check_sha256_hex(const char *msg, const char *expected_hex) {
    Sha256 s;
    sha256_init(s);
    sha256_update(s, msg, strlen(msg));
    uint8_t digest[32];
    sha256_final(s, digest);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    assert(strcmp(hex, expected_hex) == 0);
}

int main() {
    // FIPS 180-4 SHA-256 test vectors, including block-size padding boundaries.
    check_sha256_hex("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_sha256_hex("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    // 1. Missing identity fails closed: no hardcoded fallback key.
    {
        HardwareInputs in{};
        BoardKeys out{};
        memset(&out, 0xaa, sizeof(out));
        assert(!derive_keys(in, out));
        assert(out.source == UidSource::Unavailable);
        assert(bytes_all_zero(out.uid_key, sizeof(out.uid_key)));
        assert(bytes_all_zero(out.identity, sizeof(out.identity)));
        assert(bytes_all_zero(out.key_check, sizeof(out.key_check)));
    }

    // 2. Stock Pi 5 identity (blank OTP key) -> BoardIdentity, deterministic.
    HardwareInputs base{};
    base.has_mac = true;
    uint8_t mac[6] = {0x88, 0xa2, 0x9e, 0x7a, 0x05, 0xc6};
    memcpy(base.mac, mac, 6);
    base.has_serial = true;
    base.serial = 0x10000000fb95848full;
    base.board_rev = 0xe04190u;

    BoardKeys k1{}, k2{};
    assert(derive_keys(base, k1));
    assert(derive_keys(base, k2));
    assert(k1.source == UidSource::BoardIdentity);
    assert(k1.board_rev == 0xe04190u && k1.has_serial);
    assert(!bytes_all_zero(k1.uid_key, sizeof(k1.uid_key)));
    assert(memcmp(&k1, &k2, sizeof(BoardKeys)) == 0);

    // 3. All-zero OTP key still counts as blank (BoardIdentity), identical to has_otp_key=false.
    HardwareInputs blank_otp = base;
    blank_otp.has_otp_key = true;
    BoardKeys k_blank{};
    assert(derive_keys(blank_otp, k_blank));
    assert(k_blank.source == UidSource::BoardIdentity);
    assert(memcmp(&k1, &k_blank, sizeof(BoardKeys)) == 0);

    // 4. Changing MAC, serial, or board_rev changes identity, key_check, and uid_key.
    {
        HardwareInputs diff = base;
        diff.mac[5] ^= 1u;
        BoardKeys kd{};
        assert(derive_keys(diff, kd));
        assert(memcmp(kd.identity, k1.identity, 32) != 0);
        assert(memcmp(kd.key_check, k1.key_check, 16) != 0);
        assert(memcmp(kd.uid_key, k1.uid_key, 32) != 0);
    }
    {
        HardwareInputs diff = base;
        diff.serial ^= 1u;
        BoardKeys kd{};
        assert(derive_keys(diff, kd));
        assert(memcmp(kd.identity, k1.identity, 32) != 0);
        assert(memcmp(kd.key_check, k1.key_check, 16) != 0);
        assert(memcmp(kd.uid_key, k1.uid_key, 32) != 0);
    }
    {
        HardwareInputs diff = base;
        diff.board_rev = 0xd04170u;
        BoardKeys kd{};
        assert(derive_keys(diff, kd));
        assert(memcmp(kd.identity, k1.identity, 32) != 0);
        assert(memcmp(kd.key_check, k1.key_check, 16) != 0);
        assert(memcmp(kd.uid_key, k1.uid_key, 32) != 0);
    }

    // 5. Provisioned OTP key upgrades to BoardOtp, changes uid_key & key_check (tier change),
    //    while key_check never leaks any bits of otp_key (two different OTP keys on the same
    //    board yield identical key_check but distinct uid_key).
    HardwareInputs otp_a = base;
    otp_a.has_otp_key = true;
    for (uint8_t i = 0; i < 32; ++i) otp_a.otp_key[i] = static_cast<uint8_t>(0x10u + i);
    HardwareInputs otp_b = otp_a;
    otp_b.otp_key[0] ^= 0xffu;

    BoardKeys ka{}, kb{};
    assert(derive_keys(otp_a, ka));
    assert(derive_keys(otp_b, kb));
    assert(ka.source == UidSource::BoardOtp && kb.source == UidSource::BoardOtp);
    assert(memcmp(ka.identity, k1.identity, 32) == 0);
    assert(memcmp(ka.key_check, k1.key_check, 16) != 0);
    assert(memcmp(ka.key_check, kb.key_check, 16) == 0);
    assert(memcmp(ka.uid_key, k1.uid_key, 32) != 0);
    assert(memcmp(ka.uid_key, kb.uid_key, 32) != 0);

    // 6. Serial-only and MAC-only fallbacks still derive cleanly.
    {
        HardwareInputs serial_only{};
        serial_only.has_serial = true;
        serial_only.serial = 0xdeadbeef12345678ull;
        BoardKeys ks{};
        assert(derive_keys(serial_only, ks));
        assert(ks.source == UidSource::BoardIdentity);
    }
    {
        HardwareInputs mac_only{};
        mac_only.has_mac = true;
        memcpy(mac_only.mac, mac, 6);
        BoardKeys km{};
        assert(derive_keys(mac_only, km));
        assert(km.source == UidSource::BoardIdentity && !km.has_serial);
    }

    puts("PASS keystore identity and UID0 derivation");
    return 0;
}
