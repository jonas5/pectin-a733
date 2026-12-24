#pragma once
/* Board-bound keystore identity and UID0 key derivation for Raspberry Pi 5 (BCM2712).
 *
 * Pure derivation helpers live in this header so host tests can verify them directly without
 * kernel KPI stubs. Runtime hardware collection lives in keystore_identity.cpp.
 *
 * Security model:
 *  - Every Raspberry Pi 5 / CM5 / Pi 500+ has factory-fused OTP board revision, MAC address, and
 *    64-bit board serial, read via VideoCore Property Mailbox (Channel 8).
 *  - Optionally, if the user has provisioned an unlocked 256-bit device private key in OTP
 *    (mailbox tag 0x00030081, read-only; pectin never writes OTP), it is mixed into the UID0
 *    derivation (UidSource::BoardOtp).
 *  - On a stock Pi 5 where OTP private key rows are blank (all zeros), UID0 is derived from the
 *    board's factory OTP identity (UidSource::BoardIdentity): unique and stable per board so
 *    disks do not share a public key across devices, though not hardware-isolated like Apple SEP.
 *  - If board identity cannot be read at all, derivation fails closed (UidSource::Unavailable):
 *    no hardcoded fallback key is ever used. */

#include <stddef.h>
#include <stdint.h>

namespace pectin::keystore {

/* On-disk keystore partition format v1 magic and SHA-256 domain separators. */
inline constexpr char kStoreMagic[8]   = {'P', 'E', 'C', 'T', 'N', 'V', '0', '1'};
inline constexpr char kIdentityTag[]   = "pectin-nv-identity-v1";
inline constexpr char kKeyCheckTag[]   = "pectin-nv-keycheck-v1";
inline constexpr char kUidTag[]        = "pectin-uid-v1";

enum class UidSource : uint8_t {
    Unavailable   = 0,
    BoardIdentity = 1,
    BoardOtp      = 2,
};

struct HardwareInputs {
    bool has_mac;
    uint8_t mac[6];
    bool has_serial;
    uint64_t serial;
    uint32_t board_rev;
    bool has_otp_key;
    uint8_t otp_key[32];
};

struct BoardKeys {
    UidSource source;
    uint32_t board_rev;
    bool has_serial;
    uint8_t identity[32];   /* public board identity digest */
    uint8_t key_check[16];  /* stored in MetaPage.key_check (never leaks otp_key / uid_key) */
    uint8_t uid_key[32];    /* AES-256 UID0 key (IOAESAccelerator handle 0x7d0) */
};

inline const char *uid_source_name(UidSource s) noexcept {
    switch (s) {
    case UidSource::BoardOtp:      return "board-otp";
    case UidSource::BoardIdentity: return "board-identity";
    case UidSource::Unavailable:   return "unavailable";
    }
    return "unavailable";
}

inline void wipe_bytes(void *p, size_t n) noexcept {
    auto *v = static_cast<volatile uint8_t *>(p);
    for (size_t i = 0; i < n; ++i) v[i] = 0u;
}

inline bool bytes_all_zero(const void *p, size_t n) noexcept {
    const auto *b = static_cast<const uint8_t *>(p);
    uint8_t acc = 0u;
    for (size_t i = 0; i < n; ++i) acc |= b[i];
    return acc == 0u;
}

/* Freestanding FIPS 180-4 SHA-256 (used before corecrypto/IOKit are ready and in host tests). */
struct Sha256 {
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t total;
    uint32_t fill;
};

namespace detail {

inline uint32_t ror32(uint32_t x, uint32_t n) noexcept { return (x >> n) | (x << (32u - n)); }

inline constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

inline void sha256_block(Sha256 &s, const uint8_t *p) noexcept {
    uint32_t w[64];
    for (uint32_t i = 0; i < 16u; ++i) {
        w[i] = (static_cast<uint32_t>(p[4u * i]) << 24) | (static_cast<uint32_t>(p[4u * i + 1u]) << 16) |
               (static_cast<uint32_t>(p[4u * i + 2u]) << 8) | static_cast<uint32_t>(p[4u * i + 3u]);
    }
    for (uint32_t i = 16u; i < 64u; ++i) {
        const uint32_t s0 = ror32(w[i - 15u], 7u) ^ ror32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
        const uint32_t s1 = ror32(w[i - 2u], 17u) ^ ror32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
    uint32_t a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4], f = s.h[5], g = s.h[6], h = s.h[7];
    for (uint32_t i = 0; i < 64u; ++i) {
        const uint32_t t1 =
            h + (ror32(e, 6u) ^ ror32(e, 11u) ^ ror32(e, 25u)) + ((e & f) ^ (~e & g)) + kSha256K[i] + w[i];
        const uint32_t t2 = (ror32(a, 2u) ^ ror32(a, 13u) ^ ror32(a, 22u)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    s.h[0] += a;
    s.h[1] += b;
    s.h[2] += c;
    s.h[3] += d;
    s.h[4] += e;
    s.h[5] += f;
    s.h[6] += g;
    s.h[7] += h;
    wipe_bytes(w, sizeof(w));
}

}  // namespace detail

inline void sha256_init(Sha256 &s) noexcept {
    static constexpr uint32_t kInit[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    for (uint32_t i = 0; i < 8u; ++i) s.h[i] = kInit[i];
    s.total = 0u;
    s.fill = 0u;
}

inline void sha256_update(Sha256 &s, const void *data, size_t len) noexcept {
    const auto *p = static_cast<const uint8_t *>(data);
    s.total += len;
    while (len > 0u) {
        s.buf[s.fill++] = *p++;
        --len;
        if (s.fill == 64u) {
            detail::sha256_block(s, s.buf);
            s.fill = 0u;
        }
    }
}

inline void sha256_final(Sha256 &s, uint8_t out[32]) noexcept {
    const uint64_t bits = s.total * 8u;
    const uint8_t pad = 0x80u;
    sha256_update(s, &pad, 1u);
    const uint8_t zero = 0u;
    while (s.fill != 56u) sha256_update(s, &zero, 1u);
    uint8_t len_be[8];
    for (uint32_t i = 0; i < 8u; ++i) len_be[i] = static_cast<uint8_t>(bits >> (56u - 8u * i));
    sha256_update(s, len_be, 8u);
    for (uint32_t i = 0; i < 8u; ++i) {
        out[4u * i]      = static_cast<uint8_t>(s.h[i] >> 24);
        out[4u * i + 1u] = static_cast<uint8_t>(s.h[i] >> 16);
        out[4u * i + 2u] = static_cast<uint8_t>(s.h[i] >> 8);
        out[4u * i + 3u] = static_cast<uint8_t>(s.h[i]);
    }
    wipe_bytes(&s, sizeof(s));
}

inline void sha256_tagged(const char *tag, const void *a, size_t alen, const void *b, size_t blen,
                          uint8_t out[32]) noexcept {
    Sha256 s;
    sha256_init(s);
    size_t tlen = 0;
    while (tag[tlen] != '\0') ++tlen;
    sha256_update(s, tag, tlen);
    if (a && alen) sha256_update(s, a, alen);
    if (b && blen) sha256_update(s, b, blen);
    sha256_final(s, out);
}

/* Derives the board identity digest, on-disk key_check, and AES-256 UID0 key.
 * Returns false (with out zeroed and source = Unavailable) if neither MAC nor serial is valid. */
inline bool derive_keys(const HardwareInputs &in, BoardKeys &out) noexcept {
    wipe_bytes(&out, sizeof(out));
    const bool mac_ok    = in.has_mac && !bytes_all_zero(in.mac, sizeof(in.mac));
    const bool serial_ok = in.has_serial && in.serial != 0u;
    if (!mac_ok && !serial_ok) return false;

    uint8_t id_input[18]{};
    if (mac_ok) {
        for (size_t i = 0; i < 6u; ++i) id_input[i] = in.mac[i];
    }
    for (uint32_t i = 0; i < 4u; ++i) {
        id_input[6u + i] = static_cast<uint8_t>(in.board_rev >> (8u * i));
    }
    if (serial_ok) {
        for (uint32_t i = 0; i < 8u; ++i) {
            id_input[10u + i] = static_cast<uint8_t>(in.serial >> (8u * i));
        }
    }

    sha256_tagged(kIdentityTag, id_input, sizeof(id_input), nullptr, 0u, out.identity);

    const bool otp_ok = in.has_otp_key && !bytes_all_zero(in.otp_key, sizeof(in.otp_key));
    out.source = otp_ok ? UidSource::BoardOtp : UidSource::BoardIdentity;
    out.board_rev = in.board_rev;
    out.has_serial = serial_ok;

    /* Include the key tier (BoardIdentity vs BoardOtp) in key_check without touching otp_key,
     * so provisioning an OTP key later is detected as a key-tier change without leaking secret
     * material into the unencrypted metadata page. */
    const uint8_t tier = static_cast<uint8_t>(out.source);
    uint8_t check[32];
    sha256_tagged(kKeyCheckTag, &tier, sizeof(tier), out.identity, sizeof(out.identity), check);
    for (size_t i = 0; i < sizeof(out.key_check); ++i) out.key_check[i] = check[i];

    Sha256 uid_ctx;
    sha256_init(uid_ctx);
    size_t tlen = 0;
    while (kUidTag[tlen] != '\0') ++tlen;
    sha256_update(uid_ctx, kUidTag, tlen);
    sha256_update(uid_ctx, &tier, sizeof(tier));
    if (otp_ok) sha256_update(uid_ctx, in.otp_key, sizeof(in.otp_key));
    sha256_update(uid_ctx, out.identity, sizeof(out.identity));
    sha256_final(uid_ctx, out.uid_key);

    wipe_bytes(check, sizeof(check));
    wipe_bytes(id_input, sizeof(id_input));
    return true;
}

/* Runtime initialization (keystore_identity.cpp): queries VideoCore mailbox once and caches the
 * derived keys for IOAESAccelerator (UID0) and PectinNVStoreEAN. Idempotent. */
const BoardKeys &init() noexcept;
const BoardKeys &current() noexcept;

}  // namespace pectin::keystore
