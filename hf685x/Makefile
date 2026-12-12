# The first import is explicit. Rebuilding an imported tree needs no vendor BIN.
IMAGE ?= ../.agent/数字固件更新/FM100B_V1.2.0.32_20260130.bin
BUILD ?= build
LOCAL := $(BUILD)/local
PRODUCT := $(BUILD)/FM100B-reproduced.bin
PY := python3 -B
.DELETE_ON_ERROR:
.DEFAULT_GOAL := all
SRC_INCLUDES := -Isrc -Isrc/at -Isrc/nv -Isrc/session -Isrc/tasks
ARM := -mcpu=arm926ej-s -marm -Os -ffreestanding -Wall -Wextra -Werror

include mk/image.mk
include mk/research.mk
include mk/lift.mk
include mk/voice.mk
include mk/analysis.mk
include mk/business.mk
include modules/modules.mk
include experiments/m17/m17.mk
