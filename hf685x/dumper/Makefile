# Standalone reader and synthetic bus tests. No vendor input or hardware access.
CROSS ?= arm-none-eabi-
ARM := -mcpu=arm926ej-s -marm -Os -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -Werror
PY := python3 -B
.DELETE_ON_ERROR:
.PHONY: all test test-host
all: build/reader.bin

build:
	mkdir -p $@

build/reader.elf: start.S dump.c reader.ld Makefile | build
	$(CROSS)gcc $(ARM) -Wl,-T,reader.ld start.S dump.c -o $@

build/reader.bin: build/reader.elf
	$(CROSS)objcopy -O binary $< $@

build/fixture.elf: fixture.c Makefile | build
	$(CROSS)gcc $(ARM) -Wl,-Ttext=0x180000 $< -o $@ -lgcc

test-host:
	$(PY) -m unittest test_listen

test: all build/fixture.elf test-host
	$(PY) check.py build
