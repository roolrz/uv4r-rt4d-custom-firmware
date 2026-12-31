CROSS ?= arm-none-eabi-
HOST_CC ?= cc
BUILD ?= build
FREERTOS ?= $(BUILD)/vendor/freertos
AT32 ?= $(BUILD)/vendor/at32

FREERTOS_REV := 9b777ae5c5b8e9e456065a00294d1e5f5f9facf5
AT32_REV := a60472b248c39034f111ac17e7b1286549594435
CMSIS := $(AT32)/libraries/cmsis/cm4
DRIVERS := $(AT32)/libraries/drivers
PORT := $(FREERTOS)/portable/GCC/ARM_CM4F
CPU := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
FLAGS := $(CPU) -std=gnu11 -Os -g3 -ffreestanding -fexec-charset=GBK -fno-common -ffunction-sections -fdata-sections
WARN := -Wall -Wextra -Werror
SOURCE_DIRS := $(addprefix src/,app board radio service storage ui)
LOCAL_INCLUDES := $(addprefix -I,$(SOURCE_DIRS))
INCLUDES := $(LOCAL_INCLUDES) -isystem $(FREERTOS)/include -isystem $(PORT) \
	-isystem $(CMSIS)/core_support -isystem $(CMSIS)/device_support -isystem $(DRIVERS)/inc
MCU := -DAT32F423CCT7 -DUSE_STDPERIPH_DRIVER
KERNEL := $(FREERTOS)/tasks.c $(FREERTOS)/list.c $(FREERTOS)/queue.c $(PORT)/port.c
BSP := $(CMSIS)/device_support/system_at32f423.c $(addprefix $(DRIVERS)/src/at32f423_,crm.c gpio.c usart.c adc.c spi.c)
APP_SOURCES := src/app/main.c src/app/hf_trace.c src/app/task_radio.c src/app/task_device.c src/app/task_input.c
BOARD_SOURCES := src/board/startup.S src/board/board.c src/board/uart_rx.c src/board/keypad.c src/board/lcd.c
PACKET_SOURCES := src/radio/mdc1200.c src/radio/aprs.c
RADIO_SOURCES := $(PACKET_SOURCES) src/radio/packet_radio.c src/radio/aprs_hf.c src/radio/hf6853.c src/radio/dmr.c src/radio/digital_voice.c src/radio/fm.c src/radio/fm_rx.c src/radio/tone.c
SERVICE_SOURCES := src/service/cps.c src/service/console.c
STORAGE_SOURCES := src/storage/resume.c src/storage/power_store.c src/storage/packet_store.c src/storage/codeplug.c src/storage/sms.c src/storage/vfo_store.c
UI_SOURCES := src/ui/task_ui.c src/ui/i18n.c src/ui/channels.c src/ui/editors.c src/ui/format.c \
	src/ui/packet_ui.c src/ui/home.c src/ui/messages.c src/ui/panel_input.c src/ui/screens.c src/ui/service.c src/ui/hf_bridge.c
SOURCES := $(BOARD_SOURCES) $(APP_SOURCES) $(RADIO_SOURCES) $(SERVICE_SOURCES) $(STORAGE_SOURCES) $(UI_SOURCES)
LINKER := src/board/application.ld
LINK_FLAGS := -nostartfiles --specs=nosys.specs --specs=nano.specs -Wl,--gc-sections
ifeq ($(HF_BRIDGE_LAB),1)
ifneq ($(notdir $(BUILD)),hf-lab)
$(error Use make hf-lab to keep the experimental bridge out of the release package)
endif
LAB_FLAGS := -DHF_BRIDGE_LAB
endif
COMPILE_FLAGS := $(FLAGS) $(WARN) $(MCU) $(INCLUDES) $(LAB_FLAGS)

OBJECT_DIR := $(BUILD)/dmuv4r-obj
objects = $(addprefix $(OBJECT_DIR)/,$(addsuffix .o,$(basename $(1))))
APP_OBJECTS := $(call objects,$(SOURCES))
KERNEL_OBJECTS := $(KERNEL:$(FREERTOS)/%.c=$(OBJECT_DIR)/freertos/%.o)
BSP_OBJECTS := $(BSP:$(AT32)/%.c=$(OBJECT_DIR)/at32/%.o)
SMOKE_SOURCES := tests/qemu/qemu-smoke.c src/board/startup.S src/radio/hf6853.c src/radio/dmr.c src/radio/digital_voice.c \
	src/storage/codeplug.c src/radio/fm.c src/radio/fm_rx.c src/radio/tone.c
SMOKE_OBJECTS := $(call objects,$(SMOKE_SOURCES))
UI_SMOKE_OBJECTS := $(filter-out $(OBJECT_DIR)/src/board/board.o $(OBJECT_DIR)/src/board/uart_rx.o $(OBJECT_DIR)/src/board/lcd.o,$(APP_OBJECTS)) \
	$(OBJECT_DIR)/tests/qemu/qemu-ui.o
LOCAL_OBJECTS := $(sort $(APP_OBJECTS) $(SMOKE_OBJECTS) $(UI_SMOKE_OBJECTS))
OBJECTS := $(LOCAL_OBJECTS) $(KERNEL_OBJECTS) $(BSP_OBJECTS)
BUILD_CONFIG := $(OBJECT_DIR)/config
PACKAGE := $(BUILD)/dmuv4r-panel-ptt-app.bin
DUMPER_TOOLS := ../dumper-restorer/tools

.PHONY: all deps package test qemu-smoke clean FORCE
.DELETE_ON_ERROR:
all: $(BUILD)/dmuv4r-dev.hex $(BUILD)/dmuv4r-dev-app.bin

package: $(PACKAGE)

.PHONY: hf-lab
hf-lab:
	$(MAKE) BUILD="$(BUILD)/hf-lab" FREERTOS="$(FREERTOS)" AT32="$(AT32)" HF_BRIDGE_LAB=1 package test qemu-smoke

$(PACKAGE): $(BUILD)/dmuv4r-dev.hex $(BUILD)/dmuv4r-dev-app.bin tools/flash.py \
	$(DUMPER_TOOLS)/firmware_image.py $(DUMPER_TOOLS)/backup.py ../dumper-restorer/factory/firmware.hex
	python3 -B tools/flash.py --build "$(BUILD)" pack

deps:
	@sh tools/fetch-dependency.sh "$(FREERTOS)" https://github.com/FreeRTOS/FreeRTOS-Kernel.git $(FREERTOS_REV)
	@sh tools/fetch-dependency.sh "$(AT32)" https://github.com/ArteryTek/AT32F423_Firmware_Library.git $(AT32_REV)

FORCE:

export FW_VERSION
$(OBJECT_DIR)/build_version.h: FORCE tools/build_version.py
	python3 -B tools/build_version.py "$@"

$(OBJECT_DIR)/src/ui/service.o: $(OBJECT_DIR)/build_version.h

$(BUILD_CONFIG): FORCE
	@mkdir -p $(@D)
	@printf '%s\n' '$(CROSS)gcc $(COMPILE_FLAGS)' > "$@.tmp"
	@cmp -s "$@.tmp" "$@" || mv "$@.tmp" "$@"
	@rm -f "$@.tmp"

# The first build fetches the trees before make can open the vendor sources.
$(KERNEL) $(BSP): | deps
	@test -r "$@"

compile = $(CROSS)gcc $(COMPILE_FLAGS) -I$(OBJECT_DIR) -MD -MP -MF "$(@:.o=.d)" -MT "$@" -c "$<" -o "$@"

$(OBJECT_DIR)/src/board/startup.o: src/board/startup.S $(BUILD_CONFIG) Makefile | deps
	@mkdir -p $(@D)
	$(compile)

$(filter-out $(OBJECT_DIR)/src/board/startup.o,$(LOCAL_OBJECTS)): $(OBJECT_DIR)/%.o: %.c $(BUILD_CONFIG) Makefile | deps
	@mkdir -p $(@D)
	$(compile)

$(KERNEL_OBJECTS): $(OBJECT_DIR)/freertos/%.o: $(FREERTOS)/%.c $(BUILD_CONFIG) Makefile | deps
	@mkdir -p $(@D)
	$(compile)

$(BSP_OBJECTS): $(OBJECT_DIR)/at32/%.o: $(AT32)/%.c $(BUILD_CONFIG) Makefile | deps
	@mkdir -p $(@D)
	$(compile)

$(BUILD)/dmuv4r-dev.elf: $(APP_OBJECTS) $(KERNEL_OBJECTS) $(BSP_OBJECTS) $(LINKER) Makefile
	$(CROSS)gcc $(CPU) $(LINK_FLAGS) -Wl,-Map,$(@:.elf=.map) -T $(LINKER) $(filter %.o,$^) -o $@
	$(CROSS)size $@

$(BUILD)/dmuv4r-dev.hex: $(BUILD)/dmuv4r-dev.elf
	$(CROSS)objcopy -O ihex $< $@

$(BUILD)/dmuv4r-dev-app.bin: $(BUILD)/dmuv4r-dev.elf
	$(CROSS)objcopy -O binary $< $@

$(BUILD)/test-packet: tests/host/packet.c src/storage/codeplug.c src/storage/power_store.c src/storage/power_store.h src/storage/packet_store.c src/storage/packet_store.h $(PACKET_SOURCES) src/radio/packet.h src/service/crc16.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) $(filter %.c,$^) -o $@

$(BUILD)/test-bridge: tests/host/uart/bridge.c tests/host/uart/at32f423.h src/board/uart_rx.c src/board/uart_rx.h src/board/hf_transfer.h src/board/board.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) $(LAB_FLAGS) -Itests/host/uart $(filter %.c,$^) -o $@

test: $(BUILD)/test-bridge $(BUILD)/test-i18n $(BUILD)/test-resume $(BUILD)/test-packet $(BUILD)/test-hf6853 $(BUILD)/test-fm $(BUILD)/test-cps $(BUILD)/test-sms $(BUILD)/test-lcd $(BUILD)/test-keypad
	$(BUILD)/test-i18n
	$(BUILD)/test-resume
	$(BUILD)/test-packet
	$(BUILD)/test-hf6853
	$(BUILD)/test-fm
	$(BUILD)/test-cps
	$(BUILD)/test-sms
	$(BUILD)/test-lcd
	$(BUILD)/test-keypad
	$(BUILD)/test-bridge
	python3 -B -m unittest discover -s tests/host -p 'test_*.py'

$(BUILD)/test-i18n: tests/host/i18n.c src/ui/i18n.c src/ui/i18n.h src/ui/locales/en.inc src/ui/locales/zh.inc Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/i18n.c src/ui/i18n.c -o $@

$(BUILD)/test-resume: tests/host/resume.c src/storage/resume.c src/storage/resume.h src/storage/codeplug.c src/storage/codeplug.h src/board/spi_nor.h src/service/crc16.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) $(filter %.c,$^) -o $@

$(BUILD)/test-hf6853: tests/host/hf6853.c src/radio/hf6853.c src/radio/hf6853.h src/radio/hf6853_protocol.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/hf6853.c src/radio/hf6853.c -o $@

FM_TEST_SOURCES := tests/host/fm.c src/storage/codeplug.c src/radio/fm.c src/radio/tone.c src/storage/vfo_store.c
$(BUILD)/test-fm: $(FM_TEST_SOURCES) src/storage/codeplug.h src/radio/fm.h src/radio/tone.h src/radio/bk4819.h src/storage/vfo_store.h src/board/spi_nor.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) $(FM_TEST_SOURCES) -o $@

$(BUILD)/test-cps: tests/host/cps.c src/service/cps.c src/service/cps.h src/board/spi_nor.h src/service/crc16.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/cps.c src/service/cps.c -o $@

$(BUILD)/test-sms: tests/host/sms.c src/storage/sms.c src/storage/sms.h src/board/spi_nor.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/sms.c src/storage/sms.c -o $@

$(BUILD)/test-lcd: tests/host/lcd.c src/board/lcd.c src/board/lcd.h src/board/board.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/lcd.c src/board/lcd.c -o $@

$(BUILD)/test-keypad: tests/host/keypad.c src/board/keypad.c src/board/keypad.h src/board/board.h Makefile
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 $(WARN) $(LOCAL_INCLUDES) tests/host/keypad.c src/board/keypad.c -o $@

$(BUILD)/qemu-smoke.elf: $(SMOKE_OBJECTS) $(KERNEL_OBJECTS) $(LINKER) Makefile
	$(CROSS)gcc $(CPU) $(LINK_FLAGS) -T $(LINKER) $(filter %.o,$^) -o $@

$(BUILD)/qemu-ui.elf: $(UI_SMOKE_OBJECTS) $(KERNEL_OBJECTS) $(LINKER) Makefile
	$(CROSS)gcc $(CPU) $(LINK_FLAGS) -T $(LINKER) $(filter %.o,$^) -o $@

qemu-smoke: $(BUILD)/qemu-smoke.elf $(BUILD)/qemu-ui.elf $(BUILD)/dmuv4r-dev-app.bin
	python3 -B tests/qemu/check-keypad.py "$(BUILD)/dmuv4r-dev.elf" "$(BUILD)/dmuv4r-dev-app.bin" "$(CROSS)"
	python3 -B tests/qemu/qemu-smoke.py "$(BUILD)/qemu-smoke.elf" "$(CROSS)"
	python3 -B tests/qemu/qemu-smoke.py "$(BUILD)/qemu-ui.elf" "$(CROSS)"

clean:
	rm -rf "$(OBJECT_DIR)"
	rm -f "$(BUILD)/dmuv4r-dev.elf" "$(BUILD)/dmuv4r-dev.map" "$(BUILD)/dmuv4r-dev.hex" \
		"$(BUILD)/dmuv4r-dev-app.bin" "$(BUILD)/test-hf6853" "$(BUILD)/test-fm" "$(BUILD)/test-cps" "$(BUILD)/test-sms" \
		"$(BUILD)/test-resume" "$(BUILD)/test-i18n" "$(BUILD)/test-packet" "$(BUILD)/test-lcd" "$(BUILD)/test-keypad" "$(BUILD)/test-bridge" "$(BUILD)/qemu-smoke.elf" "$(BUILD)/qemu-ui.elf" "$(PACKAGE)"

-include $(OBJECTS:.o=.d)
