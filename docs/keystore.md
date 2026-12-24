# Keystore and cryptographic services

macOS on Apple’s virtual platform runs `AppleVPKeyStore` and `AppleVirtualPlatformXART` on top of two standard kernel services: `IOAESAccelerator` (for device UID0 AES-256-CBC and derived special keys) and `AppleNVMeEAN` (for persistent xART image storage). pectin provides both services natively on BCM2712 so Apple’s keystore stack runs with minimal modification.

## Architecture

| Component | Implementation | Role |
| --- | --- | --- |
| Hardware entropy | [kernel/pack.py](../kernel/pack.py) (`trng_seed_dt`) | Seeds `/chosen/random-seed` (256 B) from BCM2712 `iproc-rng200` at boot. |
| Board identity & UID0 | [kernel/runtime/keystore_identity.hpp](../kernel/runtime/keystore_identity.hpp), [keystore_identity.cpp](../kernel/runtime/keystore_identity.cpp) | Reads board serial, MAC, revision and optional 256-bit private OTP via VideoCore mailbox (`vc_mailbox.cpp`) and derives the per-board AES-256 UID0 key and partition `key_check`. |
| `IOAESAccelerator` | [kernel/runtime/aes_accel.cpp](../kernel/runtime/aes_accel.cpp) (`PectinPi5AESAccelerator`) | Runs AES-CBC/ECB/CTR on Cortex-A76 `FEAT_AES` via XNU’s `corecrypto` KPI. Serves software keys, per-board UID0 (`0x7d0`) and the family’s 13 UID-derived special keys (`0x834..0xbb7`). Returns `kIOReturnUnsupported` for Apple-fused keys (`GID0`/`GID1`, wrapped keys, H16 descrambler). |
| `AppleNVMeEAN` | [kernel/runtime/nvstore_ean.cpp](../kernel/runtime/nvstore_ean.cpp) (`PectinNVStoreEAN`) | Redirects the non-virtual `AppleNVMeEAN::ean*` methods into a double-buffered, copy-on-write, CRC32-verified GPT keystore partition (`PECTNV01`, type `F89ABB7A-0FAE-4FDF-8BE8-25943763B01B`) on the startup NVMe, microSD or USB disk. |

Because `PectinPi5AESAccelerator` provides UID0 (`0x7d0`) and `PectinNVStoreEAN` provides `AppleNVMeEAN`:

- `AppleVPKeyStore::_hw_crypt` runs unmodified through `IOAESAccelerator`.
- `AppleVirtualPlatformXART::initialize_key()`, `load()` and `save()` run unmodified through `IOAESAccelerator` and `AppleNVMeEAN`.
- `AppleVPKeyStore`’s four `_xart_*_call` platform hooks run unmodified with `waitForFunction = true`.

## Remaining kernel patches

Only two targeted patches remain in [kernel/patch.py](../kernel/patch.py) (both resolved by symbol):

1. **`_avp_late_init`**: skips the indefinite `waitForMatchingService("AppleVirtualPlatformSealedRegisters")` wait. On Apple’s virtual platform that service drives a hypervisor MMIO device (`avp,sealed-registers`, detached in `pack.py`) for cryptex/boot-policy sealed-register updates. `_avp_sealed_register_update` already checks for a `NULL` pointer and returns cleanly. Rather than fabricating sealed-register measurements without immutable hardware registers, pectin leaves the service absent.
2. **`AppleKeyStore::secureRoot()`**: returns `false` immediately instead of blocking forever on `AppleARMPE::callPlatformFunction("SecureRoot")` waiting for a sealed-snapshot `SecureRootName` callback on an unsealed bare-metal APFS root.

## Security model and tradeoffs

- **Stock Raspberry Pi 5 (`PectinUidSource = board-identity`)**: Every Pi 5, CM5 and Pi 500+ ships with factory-fused OTP board revision (`0x00010002`), MAC address (`0x00010003`) and 64-bit board serial (`0x00010004`), while the 256-bit device private OTP block (`0x00030081`) is blank (all zeros). On a stock board, UID0 is derived from `SHA-256("pectin-uid-v1" || tier || identity)`. This is unique and stable per board—so keys are not shared across pectin installations—but it is **not** hardware-isolated like Apple’s Secure Enclave: anyone with physical access to the board’s public identifiers can recompute it.
- **User-provisioned OTP key (`PectinUidSource = board-otp`)**: pectin performs a read-only probe of mailbox tag `0x00030081` (and never writes OTP). If a non-zero 256-bit key is present and readable, it is mixed into UID0 (`SHA-256("pectin-uid-v1" || tier || otp_key || identity)`), and both the mailbox DMA buffer and stack buffers are wiped immediately. The on-disk `key_check` hashes the key tier and public board identity only, never the OTP key itself.
- **Fail closed (`PectinUidSource = unavailable`)**: If board identity cannot be read at all, UID0 returns `kIOReturnUnsupported` and `PectinNVStoreEAN` runs in volatile RAM-only mode; no hardcoded fallback key is used.
- **Unsupported Apple SEP features**: Apple-fused GID keys, hardware-backed Secure Enclave ECC keys (`kSecAttrTokenIDSecureEnclave`), Apple Pay, FairPlay and Apple hardware attestation cannot be reproduced on BCM2712.

## Moving a startup drive between boards

`PectinNVStoreEAN` stores `key_check` in the `PECTNV01` metadata page to verify that the partition belongs to the current board and key tier:

- **Temporary move**: Booting a drive on a different Pi leaves the keystore partition untouched and runs in volatile (RAM-only) mode (`PectinNVMode = volatile`). Moving the drive back to its original Pi restores access to its saved xART state.
- **Permanent move (or after provisioning an OTP key)**: Boot once with `pectin_nv_rebind=1` to drop the previous board’s stored xART images and bind the partition to the current board. Your APFS volumes, user account and password-encrypted `login.keychain-db` remain intact; macOS regenerates xART and the Data Protection keychain on login.
