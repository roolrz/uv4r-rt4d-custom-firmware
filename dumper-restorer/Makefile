CROSS ?= arm-none-eabi-
BUILD ?= build
AT32 ?= ../firmware/build/vendor/at32
CMSIS := $(AT32)/libraries/cmsis/cm4
DRIVERS := $(AT32)/libraries/drivers
FLAGS := -mcpu=cortex-m4 -mthumb -std=gnu11 -Oz -flto -ffreestanding -ffunction-sections -fdata-sections -Wall -Wextra -Werror
SOURCES := src/startup.S src/main.c src/board.c
LINKER := src/layout.ld

.PHONY: all test clean
all: $(BUILD)/dmuv4r-dumper.hex $(BUILD)/dmuv4r-dumper.bin

$(BUILD)/dmuv4r-dumper.elf: $(SOURCES) src/dumper.h $(LINKER) Makefile
	@mkdir -p $(@D)
	$(CROSS)gcc $(FLAGS) -DAT32F423CCT7 -I../firmware/src/board -isystem $(CMSIS)/core_support \
		-isystem $(CMSIS)/device_support -isystem $(DRIVERS)/inc $(SOURCES) \
		-nostdlib -Wl,--gc-sections,-Map,$(@:.elf=.map) -T $(LINKER) -o $@
	$(CROSS)size $@

$(BUILD)/dmuv4r-dumper.hex: $(BUILD)/dmuv4r-dumper.elf
	$(CROSS)objcopy -O ihex $< $@

$(BUILD)/dmuv4r-dumper.bin: $(BUILD)/dmuv4r-dumper.elf
	$(CROSS)objcopy -O binary $< $@

test: all $(BUILD)/mock-dumper $(BUILD)/test-fault.elf
	python3 -B tests/test_backup.py $(BUILD)/mock-dumper
	python3 -B ../firmware/tests/qemu/qemu-smoke.py $(BUILD)/test-fault.elf $(CROSS)

$(BUILD)/mock-dumper: tests/test_board.c src/main.c src/dumper.h Makefile
	@mkdir -p $(@D)
	$(CC) -std=c11 -Wall -Wextra -Werror -Isrc src/main.c tests/test_board.c -o $@

$(BUILD)/test-fault.elf: src/startup.S tests/test_fault.c $(LINKER) Makefile
	@mkdir -p $(@D)
	$(CROSS)gcc $(FLAGS) src/startup.S tests/test_fault.c -nostdlib -Wl,--gc-sections -T $(LINKER) -o $@

clean:
	rm -f $(BUILD)/dmuv4r-dumper.elf $(BUILD)/dmuv4r-dumper.hex $(BUILD)/dmuv4r-dumper.bin \
		$(BUILD)/dmuv4r-dumper.map $(BUILD)/mock-dumper $(BUILD)/test-fault.elf
