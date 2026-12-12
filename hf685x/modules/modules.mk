MOD_DIR := $(BUILD)/modules
MOD_TOOL := $(PY) -m modules $(MOD_DIR)

# layout.py owns the module-to-C mapping. Only modular targets need it.
ifneq ($(filter modules modules-check,$(MAKECMDGOALS)),)
MOD_PAIRS := $(shell $(PY) -m modules.layout)
ifeq ($(strip $(MOD_PAIRS)),)
$(error Could not load module layout)
endif
MOD_NAMES := $(foreach pair,$(MOD_PAIRS),$(firstword $(subst =, ,$(pair))))
$(foreach pair,$(MOD_PAIRS),$(eval MOD_OBJ_$(pair)))
MODULES_C ?= $(MOD_NAMES)
ifneq ($(filter-out $(MOD_NAMES),$(MODULES_C)),)
$(error MODULES_C supports $(MOD_NAMES))
endif
endif
module_objects = $(foreach name,$(1),$(BUILD)/$(MOD_OBJ_$(name)).o)
empty :=
space := $(empty) $(empty)
MOD_PROFILE := $(subst $(space),-,$(MOD_NAMES))

.PHONY: modules-import modules-stock modules modules-check
modules-import:
	$(MOD_TOOL) import "$(IMAGE)"

$(MOD_DIR)/regions.tsv: modules/stock.py modules/layout.py tools/unpack.py
	$(MOD_TOOL) import "$(IMAGE)"

modules-stock: $(MOD_DIR)/regions.tsv
	$(MOD_TOOL) link

modules: $(MOD_DIR)/regions.tsv $(call module_objects,$(sort $(MODULES_C)))
	$(MOD_TOOL) link $(sort $(MODULES_C))

modules-check: modules-stock $(call module_objects,$(MOD_NAMES)) \
               $(BUILD)/pcm.elf $(BUILD)/workers.elf $(BUILD)/differential.elf
	$(PY) -m tools.commands $(MOD_DIR)/stock/app.bin $(MOD_DIR)
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -I$(MOD_DIR) -nostdlib -Wl,-Ttext=0x180000 tests/application.c src/at/commands.c -o $(MOD_DIR)/application.elf -lgcc
	$(MOD_TOOL) check
	arm-none-eabi-gcc $(ARM) $(SRC_INCLUDES) -DMODULE_ABI -nostdlib -Wl,-Ttext=0x180000,--just-symbols=$(MOD_DIR)/stock/app.elf tests/pcm.c -o $(MOD_DIR)/pcm-abi.elf -lgcc
	$(PY) -m tools.simulate $(BUILD)/pcm.elf $(MOD_DIR)/stock/app.bin >$(MOD_DIR)/pcm-stock.trace
	$(PY) -m tools.simulate $(MOD_DIR)/pcm-abi.elf $(MOD_DIR)/$(MOD_PROFILE)/app.bin >$(MOD_DIR)/pcm-abi.trace
	cmp $(MOD_DIR)/pcm-stock.trace $(MOD_DIR)/pcm-abi.trace
	@echo "40 PCM blocks and vocoder state agree across raw and typed ARM calls"
