.PHONY: all import verify test compare

all: $(PRODUCT)

import:
	$(PY) -m tools.recover "$(IMAGE)" "$(LOCAL)"

$(LOCAL)/image.S $(LOCAL)/prefix.hex:
	@echo "Import your local FM100B image first with make import" >&2
	@exit 1

$(BUILD)/fm100.o: $(LOCAL)/image.S $(wildcard $(LOCAL)/*.S) src/reset.S src/layout.S Makefile mk/image.mk
	arm-none-eabi-as -mcpu=arm926ej-s -I $(LOCAL) -o $@ $<

$(BUILD)/fm100.elf: $(BUILD)/fm100.o src/fm100.ld src/memory.ld
	arm-none-eabi-ld -T src/fm100.ld -Map=$(BUILD)/fm100.map -o $@ $<

$(BUILD)/app.bin: $(BUILD)/fm100.elf
	arm-none-eabi-objcopy -O binary $< $@

$(PRODUCT): $(BUILD)/app.bin $(LOCAL)/prefix.hex tools/rebuild.py tools/unpack.py
	$(PY) -m tools.rebuild $< $(LOCAL)/prefix.hex $@

verify: $(PRODUCT)
	cmp "$(IMAGE)" "$<"
	$(PY) -m tools.unpack "$<"

test:
	$(PY) -m unittest tests.test_unpack tests.test_modules tests.test_dispatch

compare: $(PRODUCT)
	$(PY) -m tools.probe "$<"

.PHONY: help
help:
	@printf '%s\n' \
	  'HF685x / FM100B 1.2.0.32' \
	  '  test             Run unit tests without a vendor image' \
	  '  modules-stock    Link the original application from binary objects' \
	  '  modules          Select C adapters with MODULES_C="uart workers"' \
	  '  modules-check    Compare all adapter selections and the vocoder ABI' \
	  '  import           Prepare the separate assembly-based research build' \
	  '  verify           Compare the complete rebuilt package with IMAGE' \
	  '  business         Generate command, event and service indexes' \
	  '  standalone       Build and test the private host C project' \
	  '  check            Run the research and baseline regression suite' \
	  '  reproduce        Compare independent clean builds' \
	  '  m17              Run the optional offline receive experiment'
