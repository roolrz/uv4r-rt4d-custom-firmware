.PHONY: port-status
port-status: pcm inventory
	$(PY) lift/report.py $(BUILD)
	$(PY) lift/modules.py $(BUILD)

check: port-status

.PHONY: standalone
standalone: $(BUILD)/prompts.inc $(LIFT)/sources.txt $(BUILD)/commands.inc $(BUILD)/events.inc $(BUILD)/services.inc pcm-arm
	$(PY) lift/standalone.py $(BUILD)
	$(MAKE) -C $(BUILD)/c-only check

$(LIFT)/host_commands: tests/host_commands.c src/at/commands.c src/at/commands.h $(BUILD)/commands.inc $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) -Ilift $(filter %.c %.a,$^) -o $@

.PHONY: host-commands
host-commands: $(LIFT)/host_commands
	$<

lift: host-commands

$(LIFT)/startup-data: tests/startup_data.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $^ -o $@

.PHONY: startup-data
startup-data: $(LIFT)/startup-data
	$<

lift: startup-data

.PHONY: service-data
$(BUILD)/service-data.elf: tests/service_data.c Makefile mk/analysis.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@

service-data: $(BUILD)/service-data.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/service_data.py $^

research: service-data

.PHONY: environment
$(BUILD)/environment.elf: tests/environment.c Makefile mk/analysis.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

environment: $(BUILD)/environment.elf $(BUILD)/app.bin $(BUILD)/research.elf
	$(PY) tests/service_data.py $^

research: environment

.PHONY: steps
$(BUILD)/steps.elf: tests/steps.c
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -nostdlib -Wl,-Ttext=0x180000 $< -o $@ -lgcc

$(LIFT)/steps: tests/steps.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -DHOST -Ilift $^ -o $@

$(LIFT)/control: tests/control.c $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $^ -o $@

steps: $(BUILD)/steps.elf $(LIFT)/steps $(BUILD)/app.bin $(LIFT)/control
	$(PY) tests/steps.py $^

check: steps

.PHONY: package-map
package-map: steps $(PRODUCT)
	$(PY) -m tools.package_map $(BUILD) $(PRODUCT)

check: package-map
