CROSS ?= aarch64-linux-gnu-
CXX   := $(CROSS)g++
AS    := $(CROSS)gcc
LD    := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy

CXXFLAGS := -std=c++20 -O2 -ffreestanding -fno-exceptions -fno-rtti \
            -mgeneral-regs-only -Wall -Wextra -Werror

all: pectin-a733-probe.img

start.o: start.S
	$(AS) -c $< -o $@

probe.o: probe.cpp ../sun60iw2_hw.hpp ../uart_log.hpp ../platform.hpp ../../../kernel/translation/gicv3.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

probe.elf: start.o probe.o probe.ld
	$(LD) -T probe.ld start.o probe.o -o $@

pectin-a733-probe.img: probe.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -f start.o probe.o probe.elf pectin-a733-probe.img
