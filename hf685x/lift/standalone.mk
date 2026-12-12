# Offline host model. All generated and vendor-derived files stay local.
CC ?= cc
AR ?= ar
CFLAGS ?= -O0
FLAGS := -std=c11 -Wall -Wextra -Werror
SOURCES := $(shell cat sources.txt)
OBJS := $(SOURCES:.c=.o) machine.o

.PHONY: all check
all: libfm100.a pcm boot storage uart startup-data events-test requests-test router-test codeplug-test session-test radio_controls-test msgproc-test app_events-test task_timers-test audio_controls-test indicators-test ccl-test nv-test kv40-test image-test profile-test settings-test call-test

AT_SRC := radio_controls.c msgproc.c app_events.c task_timers.c audio_controls.c indicators.c ccl.c kv_image.c kv40.c nv.c channel_profile.c link.c prompt.c scan.c call_events.c channel_events.c directory.c record_actions.c squelch.c options.c parameter_records.c table_requests.c radio_settings.c session.c codeplug.c router.c commands.c events.c notifications.c controller.c requests.c receive.c
AT_HEADERS := timer_ops.h frame_format.h service_pc.h radio_controls.h msgproc.h app_events.h task_timers.h audio_controls.h indicators.h ccl.h kv_image.h kv40.h nv.h channel_profile.h scan.h session.h codeplug.h prompts.inc services.inc router.h events.h controller.h requests.h receive.h commands.h commands.inc events.inc
libat.a: $(AT_SRC:.c=.o)
	$(AR) rcs $@ $^

$(AT_SRC:.c=.o): $(AT_HEADERS)

events-test requests-test: flows.h

events-test: events-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

codeplug-test: codeplug-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

call-test: call-test.c libat.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

settings-test: settings-test.c libat.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

image-test: image-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

kv40-test: kv40-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

nv-test: nv-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

profile-test: profile-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

msgproc-test: msgproc-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

app_events-test: app_events-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

task_timers-test: task_timers-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

radio_controls-test: radio_controls-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

audio_controls-test: audio_controls-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

indicators-test: indicators-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

ccl-test: ccl-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

session-test: session-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $^ -o $@

router-test: router-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

requests-test: requests-test.c libat.a libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@


%.o: %.c machine.h
	$(CC) $(CFLAGS) $(FLAGS) -c $< -o $@

libfm100.a: $(OBJS)
	$(AR) rcs $@ $(OBJS)

pcm: pcm.c libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) -DLIFTED -DRUN_BLOCKS $^ -o $@

boot: boot.c libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

storage: storage-test.c storage.c storage.h libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

uart: host_commands.c commands.c commands.h commands.inc libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

startup-data: startup_data.c libfm100.a
	$(CC) $(CFLAGS) $(FLAGS) $(filter %.c %.a,$^) -o $@

check: all
	./startup-data
	./uart
	./events-test
	./requests-test
	./router-test
	./msgproc-test
	./app_events-test
	./task_timers-test
	./radio_controls-test
	./audio_controls-test
	./indicators-test
	./ccl-test
	./session-test
	./settings-test
	./call-test
	./image-test
	./kv40-test
	./nv-test
	./profile-test
	./codeplug-test
	./boot
	./storage
	./pcm >pcm.trace
	cmp expected.trace pcm.trace
	@echo "Standalone host C matches stock ARM"
