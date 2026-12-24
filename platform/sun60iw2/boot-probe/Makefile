CROSS ?= aarch64-linux-gnu-
CXX   := $(CROSS)g++
AS    := $(CROSS)gcc
LD    := $(CROSS)ld
NM    := $(CROSS)nm
OBJCOPY := $(CROSS)objcopy
PYTHON  := python3 -B

CXXFLAGS := -std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti \
            -mgeneral-regs-only -Wall -Wextra -Werror

all: pectin-a733-probe.img

start.o: start.S
	$(AS) -c $< -o $@

probe.o: probe.cpp ../sun60iw2_hw.hpp ../uart_log.hpp ../platform.hpp ../../../kernel/translation/gicv3.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

probe.elf: start.o probe.o probe.ld
	$(LD) -T probe.ld start.o probe.o -o $@

probe_payload.bin: probe.elf
	$(OBJCOPY) -O binary $< $@
	@END_HEX=$$($(NM) $< | awk '$$3 == "_end" { print $$1 }'); \
	$(PYTHON) -c "from pathlib import Path; p=Path('$@'); span=int('$$END_HEX',16)-0x40080040; data=p.read_bytes(); p.write_bytes(data.ljust(span, b'\x00'))"

pectin-a733-probe.img: probe_payload.bin ../../../kernel/sun60iw2_pack.py ../../device-tree/sun60iw2_edt.py
	PYTHONPATH=../../../kernel:../../device-tree $(PYTHON) -c "from pathlib import Path; import sun60iw2_edt, sun60iw2_pack; adt=sun60iw2_edt.build_sun60iw2_adt(board_key='bananapi-m8', bootargs='console=ttyS0,115200 -v pectin_probe=1'); sun60iw2_pack.write_image(Path('$@'), Path('probe_payload.bin').read_bytes(), adt, command=b'console=ttyS0,115200 -v pectin_probe=1')"

clean:
	rm -f start.o probe.o probe.elf probe_payload.bin pectin-a733-probe.img
