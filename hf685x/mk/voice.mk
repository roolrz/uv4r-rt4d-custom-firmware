VOICE_FLAGS := -std=c11 -Wall -Wextra -Werror -O2 -DNATIVE_VOICE -Isrc
VOICE_HEADERS := src/voice.h src/fixed.h src/voice_tables.h

$(VOICE)/tables.c: $(BUILD)/app.bin tools/voice_tables.py
	@mkdir -p $(VOICE)
	$(PY) -m tools.voice_tables $< $@

$(VOICE)/libvoice.a: src/voice.c src/fixed.c $(VOICE)/tables.c $(VOICE_HEADERS) Makefile mk/voice.mk
	cc $(VOICE_FLAGS) -c src/voice.c -o $(VOICE)/voice.o
	cc $(VOICE_FLAGS) -c src/fixed.c -o $(VOICE)/fixed.o
	cc $(VOICE_FLAGS) -c $(VOICE)/tables.c -o $(VOICE)/tables.o
	ar rcs $@ $(VOICE)/voice.o $(VOICE)/fixed.o $(VOICE)/tables.o

$(VOICE)/native: tests/voice.c $(VOICE)/libvoice.a
	cc $(VOICE_FLAGS) $^ -o $@

$(VOICE)/stock.elf: tests/voice.c src/voice.h Makefile mk/voice.mk
	@mkdir -p $(VOICE)
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -nostdlib -Wl,-Ttext=0x180000 \
		-Wl,--defsym=voice_init=0x26cc8,--defsym=voice_reference=0x262cc \
		-Wl,--defsym=voice_encode=0x26cf0,--defsym=voice_decode=0x26370 $< -o $@ -lgcc

.PHONY: voice
voice: $(VOICE)/stock.elf $(VOICE)/native $(BUILD)/app.bin
	$(PY) -m tools.simulate $< $(BUILD)/app.bin > $(VOICE)/stock.trace
	$(VOICE)/native > $(VOICE)/native.trace
	diff -u $(VOICE)/stock.trace $(VOICE)/native.trace
	@echo "8192 native voice blocks agree with ARM traces"

check: voice

.PHONY: pcm pcm-arm
$(BUILD)/pcm.elf: tests/pcm.c Makefile mk/voice.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@

$(LIFT)/pcm: tests/pcm.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -DLIFTED -Ilift $^ -o $@

pcm-arm: $(BUILD)/pcm.elf $(BUILD)/app.bin $(BUILD)/research.elf
	@set -e; tmp=$$(mktemp -d "$(BUILD)/pcm.XXXXXX"); \
	trap 'rm -f "$$tmp/port.bin" "$$tmp/stock.trace" "$$tmp/port.trace"; rmdir "$$tmp"' EXIT; \
	arm-none-eabi-objcopy -O binary $(BUILD)/research.elf "$$tmp/port.bin"; \
	$(PY) -m tools.simulate $< $(BUILD)/app.bin >"$$tmp/stock.trace"; \
	$(PY) -m tools.simulate $< "$$tmp/port.bin" >"$$tmp/port.trace"; \
	cmp "$$tmp/stock.trace" "$$tmp/port.trace"; \
	mv "$$tmp/port.bin" $(BUILD)/pcm-port.bin; \
	mv "$$tmp/port.trace" $(BUILD)/pcm-port.trace; \
	mv "$$tmp/stock.trace" $(BUILD)/pcm-stock.trace

$(LIFT)/pcm-blocks: tests/pcm.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -DLIFTED -DRUN_BLOCKS -Ilift $^ -o $@

pcm: pcm-arm $(LIFT)/pcm $(LIFT)/pcm-blocks
	$(LIFT)/pcm-blocks >$(BUILD)/pcm-blocks.trace
	cmp $(BUILD)/pcm-stock.trace $(BUILD)/pcm-blocks.trace
	$(LIFT)/pcm >$(BUILD)/pcm-native.trace 2>$(BUILD)/pcm-hits.tsv || { cat $(BUILD)/pcm-hits.tsv >&2; exit 1; }
	cmp $(BUILD)/pcm-stock.trace $(BUILD)/pcm-native.trace
	@echo "40 PCM blocks agree across stock ARM, ported ARM and host C"

research: pcm-arm
check: pcm
