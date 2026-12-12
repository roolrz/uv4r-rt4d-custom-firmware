# Host-only translated ARM code. Never linked into a radio update.
LIFT := $(BUILD)/lift
VOICE := $(BUILD)/voice
.PHONY: lift
$(LIFT)/sources.txt: $(BUILD)/app.bin lift/generate.py lift/arm.py lift/data.py lift/functions.py \
    tools/references.py src/port.ld tools/recover.py src/kernel/stock.ld src/vector.ld
	$(PY) lift/generate.py $< $(LIFT)

$(LIFT)/libfm100.a: $(LIFT)/sources.txt lift/build.py lift/machine.c lift/machine.h
	$(PY) lift/build.py $(LIFT)

$(LIFT)/test: tests/lift.c src/receive.c src/receive.h src/voice.h $(LIFT)/libfm100.a $(VOICE)/libvoice.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift tests/lift.c src/receive.c $(LIFT)/libfm100.a $(VOICE)/libvoice.a -o $@

lift: $(LIFT)/test
	$<

check: lift

.PHONY: integrated
$(BUILD)/kernel-module.elf: src/vector.c src/vector.h src/fixed.h $(KERNEL_C) $(KERNEL_DIR)/kernel.h src/timer_ops.h \
    $(KERNEL_DIR)/imports.ld Makefile mk/lift.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x170000,-e,system_entry,--defsym=quotient16=0x16730,--defsym=copy_samples=0x16f54 src/vector.c $(KERNEL_C) $(KERNEL_DIR)/imports.ld -o $@ -lgcc

$(BUILD)/roundtrip.elf: tests/roundtrip.c Makefile mk/lift.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

integrated: $(BUILD)/research.elf $(BUILD)/kernel-module.elf $(BUILD)/workers.elf $(BUILD)/app.bin \
    $(BUILD)/roundtrip.elf $(BUILD)/differential.elf
	$(PY) tests/integrated.py $^

research: integrated

$(LIFT)/boot: tests/boot.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $^ -o $@

.PHONY: boot-trace
boot-trace: $(LIFT)/boot
	$<
lift: boot-trace

$(LIFT)/storage: tests/storage.c src/storage.c src/storage.h $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $(SRC_INCLUDES) $(filter %.c %.a,$^) -o $@

.PHONY: storage
storage: $(LIFT)/storage
	$<
lift: storage

.PHONY: partitions
$(BUILD)/partitions.elf: tests/partitions.c Makefile mk/lift.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

partitions: $(BUILD)/partitions.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/partitions.py $^

research: partitions

$(LIFT)/constants-test: tests/constants.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $^ -o $@

.PHONY: constants
constants: $(LIFT)/constants-test $(BUILD)/app.bin
	$(PY) tests/constants.py $^

lift: constants

$(BUILD)/serial.elf: tests/serial.c src/ring.h Makefile mk/lift.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

.PHONY: serial
serial: $(BUILD)/serial.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/serial.py $^

research: serial

$(BUILD)/stream.elf: tests/stream.c Makefile mk/lift.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

.PHONY: stream
stream: $(BUILD)/stream.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/serial.py $^

research: stream
