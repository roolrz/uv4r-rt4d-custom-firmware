.PHONY: events
$(BUILD)/events.inc: tools/events.py tools/commands.py $(BUILD)/app.bin
	$(PY) -m tools.events $(BUILD)

$(LIFT)/events: tests/flows.h tests/events.c src/at/events.c src/at/notifications.c src/at/controller.c \
    src/at/controller.h src/at/requests.c src/at/frame_format.h src/at/requests.h src/at/commands.c src/receive.c src/at/events.h \
    src/receive.h src/at/commands.h $(BUILD)/events.inc $(BUILD)/commands.inc $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) -Ilift $(filter %.c %.a,$^) -o $@

events: $(LIFT)/events
	$< $(BUILD)/events-observed.tsv

check: events

.PHONY: requests
$(LIFT)/requests: tests/flows.h tests/requests.c src/at/requests.c src/at/frame_format.h src/at/commands.c src/at/commands.h \
    src/at/requests.h $(BUILD)/commands.inc $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) -Ilift $(filter %.c %.a,$^) -o $@

requests: $(LIFT)/requests
	$< $(BUILD)/requests-observed.tsv

check: requests

.PHONY: at-oracle
$(BUILD)/book-oracle.elf: ARM += -DBOOK_ORACLE
$(BUILD)/book-oracle.elf $(BUILD)/at-oracle.elf: src/session/codeplug.c src/session/codeplug.h \
    tests/events.c tests/at_arm.h tests/at_oracle.h src/at/events.c src/at/notifications.c \
    src/at/controller.c src/at/requests.c src/at/frame_format.h src/at/commands.c src/receive.c src/at/controller.h \
    src/at/requests.h src/at/events.h src/receive.h src/at/commands.h $(BUILD)/commands.inc \
    $(BUILD)/events.inc lift/machine.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -I$(BUILD) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

at-oracle: $(BUILD)/at-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

.PHONY: book-oracle
book-oracle: $(BUILD)/book-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

check: at-oracle book-oracle

.PHONY: router
$(BUILD)/services.inc: tools/services.py tools/events.py tools/commands.py tools/recover.py $(BUILD)/app.bin
	$(PY) -m tools.services $(BUILD)

$(LIFT)/router: tests/router.c
$(LIFT)/session: tests/session.c
SESSION_CORE := session call_events channel_events directory record_actions squelch \
                options parameter_records table_requests radio_settings prompt link \
                scan channel_profile codeplug
SESSION_TASKS := msgproc app_events router ccl
SESSION_INPUTS := $(addprefix src/session/,$(addsuffix .c,$(SESSION_CORE))) \
                  $(wildcard src/session/*.h) src/tasks/service_pc.h src/at/frame_format.h \
                  $(addprefix src/tasks/,$(addsuffix .c,$(SESSION_TASKS))) \
                  $(addprefix src/tasks/,$(addsuffix .h,$(SESSION_TASKS))) \
                  src/nv/nv.c src/nv/nv.h src/at/controller.h src/at/requests.h \
                  $(BUILD)/prompts.inc $(BUILD)/services.inc
$(LIFT)/router $(LIFT)/session: $(SESSION_INPUTS) $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) -Ilift $(filter %.c %.a,$^) -o $@

router: $(LIFT)/router
	$<

.PHONY: session
session: $(LIFT)/session
	FM100_SESSION_TRACE=$(BUILD)/session-observed.tsv $<

check: router session

.PHONY: codeplug
$(LIFT)/codeplug: tests/codeplug.c src/session/codeplug.c src/session/codeplug.h src/at/controller.h \
    src/at/requests.h $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift $(filter %.c %.a,$^) -o $@

codeplug: $(LIFT)/codeplug
	$<

check: codeplug

.PHONY: business
business: events requests router codeplug session $(BUILD)/services.inc
	$(PY) -m tools.flows $(BUILD)

check: business

.PHONY: session-oracle
$(BUILD)/session-oracle.elf: tests/session.c tests/at_arm.h $(SESSION_INPUTS) lift/machine.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -I$(BUILD) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

session-oracle: $(BUILD)/session-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

check: session-oracle

.PHONY: nv channel-profile profile-oracle
$(LIFT)/nv: tests/nv.c src/nv/nv.c src/nv/nv.h $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift $(filter %.c %.a,$^) -o $@

nv: $(LIFT)/nv
	$<

PROFILE_INPUTS := tests/channel_profile.c src/session/channel_profile.c src/session/channel_profile.h \
    src/session/codeplug.c src/session/codeplug.h src/at/controller.h src/at/requests.h lift/machine.h
$(LIFT)/channel-profile: $(PROFILE_INPUTS) $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift $(filter %.c %.a,$^) -o $@

channel-profile: $(LIFT)/channel-profile
	$<

$(BUILD)/profile-oracle.elf: $(PROFILE_INPUTS) tests/at_arm.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

profile-oracle: $(BUILD)/profile-oracle.elf $(BUILD)/app.bin
	$(PY) -m tools.simulate $^

business: nv channel-profile
check: profile-oracle

.PHONY: settings nv-oracle
$(BUILD)/settings: tests/settings.c src/tasks/radio_controls.c src/tasks/radio_controls.h \
    src/nv/kv_image.c src/nv/kv_image.h src/nv/kv40.c src/nv/kv40.h $(SESSION_INPUTS)
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) $(filter %.c,$^) -o $@

settings: $(BUILD)/settings
	$<

$(BUILD)/nv-oracle.elf: tests/nv.c tests/at_arm.h src/nv/nv.c src/nv/nv.h lift/machine.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

nv-oracle: $(BUILD)/nv-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

business: settings
check: nv-oracle

.PHONY: kv40 kv40-oracle
KV_INPUTS := tests/kv40.c src/nv/kv40.c src/nv/kv40.h src/nv/nv.h lift/machine.h
$(LIFT)/kv40: $(KV_INPUTS) $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift $(filter %.c %.a,$^) -o $@

kv40: $(LIFT)/kv40
	$<

$(BUILD)/kv40-oracle.elf: $(KV_INPUTS) tests/at_arm.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

kv40-oracle: $(BUILD)/kv40-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

business: kv40
check: kv40-oracle

.PHONY: kv-image image-oracle
IMAGE_INPUTS := tests/kv_image.c src/nv/kv_image.c src/nv/kv_image.h src/nv/kv40.c src/nv/kv40.h \
    src/nv/nv.c src/nv/nv.h lift/machine.h
$(LIFT)/kv-image: $(IMAGE_INPUTS) $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -Ilift $(filter %.c %.a,$^) -o $@

kv-image: $(LIFT)/kv-image
	$<

$(BUILD)/image-oracle.elf: $(IMAGE_INPUTS) tests/at_arm.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

image-oracle: $(BUILD)/image-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

business: kv-image
check: image-oracle

$(BUILD)/prompts.inc: lift/prompt_catalog.c lift/machine.h $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $< $(LIFT)/libfm100.a -o $(BUILD)/prompt_catalog
	$(BUILD)/prompt_catalog >$@

.PHONY: ccl ccl-oracle
CCL_INPUTS := tests/ccl.c $(SESSION_INPUTS) lift/machine.h
$(LIFT)/ccl: $(CCL_INPUTS) $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror $(SRC_INCLUDES) -I$(BUILD) -Ilift $(filter %.c %.a,$^) -o $@

ccl: $(LIFT)/ccl
	$<

$(BUILD)/ccl-oracle.elf: $(CCL_INPUTS) tests/at_arm.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -I$(BUILD) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

ccl-oracle: $(BUILD)/ccl-oracle.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

business: ccl
check: ccl-oracle

SERVICE_TESTS := radio_controls msgproc app_events indicators audio_controls task_timers
SERVICE_ORACLES := $(addsuffix -oracle,$(SERVICE_TESTS))
.PHONY: $(SERVICE_TESTS) $(SERVICE_ORACLES)
$(SERVICE_TESTS): %: $(LIFT)/%
	$<

$(addprefix $(LIFT)/,$(SERVICE_TESTS)): $(LIFT)/%: tests/%.c src/tasks/%.c src/tasks/%.h \
    src/tasks/router.h src/timer_ops.h src/tasks/service_pc.h src/at/frame_format.h lift/machine.h $(LIFT)/libfm100.a
	cc -std=c11 -O2 -Wall -Wextra -Werror -Ilift $(SRC_INCLUDES) $(filter %.c %.a,$^) -o $@

$(addprefix $(BUILD)/,$(addsuffix .elf,$(SERVICE_ORACLES))): $(BUILD)/%-oracle.elf: tests/%.c \
    src/tasks/%.c src/tasks/%.h src/tasks/router.h src/timer_ops.h src/tasks/service_pc.h src/at/frame_format.h lift/machine.h tests/at_arm.h
	arm-none-eabi-gcc $(ARM) -DARM_ORACLE $(SRC_INCLUDES) -Ilift -nostdlib -Wl,-Ttext=0x180000,--defsym=ram=0 $(filter %.c,$^) -o $@ -lc -lgcc

$(SERVICE_ORACLES): %: $(BUILD)/%.elf $(BUILD)/app.bin
	$(PY) tests/at_oracle.py $^

business: $(SERVICE_TESTS)
check: $(SERVICE_ORACLES)
