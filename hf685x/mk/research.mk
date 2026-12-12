.PHONY: differential
$(BUILD)/differential.elf: src/voice.c src/voice.h src/voice_tables.h src/vector.c src/vector.h \
    src/fixed.c src/fixed.h src/receive.c src/receive.h tests/differential.c Makefile mk/research.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -nostdlib -Wl,-Ttext=0x180000 $(filter %.c,$^) -o $@ -lgcc

differential: $(BUILD)/differential.elf $(PRODUCT)
	$(PY) -m tools.simulate $< $(BUILD)/app.bin

# This ELF is only for emulation. No container target depends on it.
PORT_FLAGS := $(ARM) -fno-inline -ffunction-sections -DFM100_PORT
$(BUILD)/port.S: $(LOCAL)/image.S $(wildcard $(LOCAL)/*.S) tools/port.py
	$(PY) -m tools.port $(LOCAL) $@

$(BUILD)/port.o: $(BUILD)/port.S src/reset.S src/layout.S
	arm-none-eabi-as -mcpu=arm926ej-s -o $@ $<

$(BUILD)/%.o: src/%.c src/receive.h Makefile mk/research.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(PORT_FLAGS) -c $< -o $@

$(addprefix $(BUILD)/,uart.o workers.o message.o stream.o serial.o): src/at/frame_format.h
$(BUILD)/frame.o $(BUILD)/abi.o: src/rx_map.h
$(BUILD)/fixed.o $(BUILD)/voice.o: src/fixed.h src/voice_tables.h
$(BUILD)/profile.o: src/fixed.h
$(BUILD)/codec.o: src/fixed.h src/voice.h src/vocoder.h
$(BUILD)/voice.o: src/voice.h
$(BUILD)/ring.o $(BUILD)/serial.o: src/ring.h

$(BUILD)/research.elf: $(BUILD)/environment.o $(BUILD)/startup_data.o $(BUILD)/fft.o $(BUILD)/profile.o \
    $(BUILD)/conditioning.o $(BUILD)/codec.o $(BUILD)/port.o $(BUILD)/voice.o $(BUILD)/stream.o \
    $(BUILD)/serial.o $(BUILD)/ring.o $(BUILD)/fixed.o $(BUILD)/partitions.o $(BUILD)/services.o \
    $(BUILD)/workers.o $(BUILD)/frame.o $(BUILD)/message.o $(BUILD)/uart.o $(BUILD)/abi.o $(BUILD)/audio.o \
    $(BUILD)/receive.o src/port.ld src/memory.ld
	arm-none-eabi-ld -T src/port.ld -Map=$(BUILD)/research.map -o $@ $(filter %.o,$^)

.PHONY: research check
research: $(BUILD)/research.elf differential
	$(PY) -m tools.probe $(PRODUCT) --research $< $(BUILD)/differential.elf

check: verify test research

.PHONY: reproduce
reproduce:
	$(PY) tests/reproduce.py "$(IMAGE)"

KERNEL_DIR := src/kernel
KERNEL_C := $(wildcard $(KERNEL_DIR)/*.c)
KERNEL_TEST := tests/kernel.c $(KERNEL_DIR)/kernel.h Makefile mk/research.mk
KERNEL_CC := arm-none-eabi-gcc $(ARM) -I$(KERNEL_DIR) -nostdlib -Wl,-Ttext=0x180000

$(BUILD)/kernel-stock.elf: $(KERNEL_TEST) $(KERNEL_DIR)/stock.ld
	@mkdir -p $(BUILD)
	$(KERNEL_CC) $< $(KERNEL_DIR)/stock.ld -o $@ -lgcc

$(BUILD)/kernel-c.elf: $(KERNEL_TEST) src/timer_ops.h $(KERNEL_C) $(KERNEL_DIR)/imports.ld
	@mkdir -p $(BUILD)
	$(KERNEL_CC) $< $(KERNEL_C) $(KERNEL_DIR)/imports.ld -o $@ -lgcc

.PHONY: kernel
kernel: $(BUILD)/kernel-stock.elf $(BUILD)/kernel-c.elf $(BUILD)/app.bin
	$(PY) -m tools.simulate $(BUILD)/kernel-stock.elf $(BUILD)/app.bin > $(BUILD)/stock.trace
	$(PY) -m tools.simulate $(BUILD)/kernel-c.elf $(BUILD)/app.bin > $(BUILD)/kernel.trace
	diff -u $(BUILD)/stock.trace $(BUILD)/kernel.trace
	cat $(BUILD)/kernel.trace

research: kernel

.PHONY: inventory
inventory: $(BUILD)/app.bin $(BUILD)/kernel-c.elf $(BUILD)/commands.inc
	$(PY) -m tools.inventory $< $(BUILD)/kernel-c.elf $(BUILD)/coverage.tsv
	$(PY) -m tools.references $< $(BUILD)

research: inventory

.PHONY: application
$(BUILD)/commands.inc: tools/commands.py $(BUILD)/app.bin
	$(PY) -m tools.commands $(BUILD)/app.bin $(BUILD)

$(BUILD)/application.elf: tests/application.c src/at/commands.c src/at/commands.h $(BUILD)/commands.inc Makefile mk/research.mk
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -I$(BUILD) -nostdlib -Wl,-Ttext=0x180000 $(filter %.c,$^) -o $@ -lgcc

application: $(BUILD)/application.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/application.py $^

research: application

.PHONY: workers
$(BUILD)/workers.elf: tests/workers.c Makefile mk/research.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

workers: $(BUILD)/workers.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/workers.py $^

research: workers
