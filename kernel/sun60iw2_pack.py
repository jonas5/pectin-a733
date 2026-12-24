"""Pack a sun60iw2 kernel payload, Apple DeviceTree (ADT), and BootArguments into an ARM64 Image."""
from __future__ import annotations

import struct
from pathlib import Path

from image import align64, sun60iw2_boot_args


ARM64_IMAGE_MAGIC = b"ARM\x64"
HEADER_SIZE = 64


def pack_image(
    kernel_payload: bytes,
    adt_blob: bytes,
    *,
    load_base: int = 0x40080000,
    command: bytes = b"console=ttyS0,115200 -v",
) -> bytes:
    """Assemble an ARM64 bootable Image containing kernel + aligned ADT + BootArguments."""
    kernel_off = HEADER_SIZE
    adt_off = align64(kernel_off + len(kernel_payload))
    args_off = align64(adt_off + len(adt_blob))

    bargs = sun60iw2_boot_args(
        reserved_end=load_base + args_off + 4096,
        tree=load_base + adt_off,
        tree_length=len(adt_blob),
        command=command,
    ).encode()

    total_size = align64(args_off + len(bargs))
    out = bytearray(total_size)

    # Linux ARM64 Image header (branch over header, text_offset=0x80000, image_size, ARM\x64 magic)
    branch_to_payload = 0x14000000 | ((HEADER_SIZE // 4) & 0x03FFFFFF)
    struct.pack_into(
        "<IIQQQQQQ4sI",
        out,
        0,
        branch_to_payload,
        0,
        0x00080000,
        total_size,
        0,
        0,
        0,
        0,
        ARM64_IMAGE_MAGIC,
        0,
    )

    out[kernel_off:kernel_off + len(kernel_payload)] = kernel_payload
    out[adt_off:adt_off + len(adt_blob)] = adt_blob
    out[args_off:args_off + len(bargs)] = bargs
    return bytes(out)


def write_image(out_path: Path, kernel_payload: bytes, adt_blob: bytes, **kwargs) -> Path:
    data = pack_image(kernel_payload, adt_blob, **kwargs)
    out_path.write_bytes(data)
    return out_path
