# Receive-only experiment. No update or production target links these objects.
.PHONY: m17
$(BUILD)/m17-host: experiments/m17/m17.c experiments/m17/m17_rx.c experiments/m17/m17_rx.h src/receive.h experiments/m17/m17.mk
	@mkdir -p $(BUILD)
	cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc -Iexperiments/m17 $(filter %.c,$^) -o $@

$(BUILD)/m17.elf: experiments/m17/m17.c experiments/m17/m17_rx.c src/frame.c src/rx_map.h experiments/m17/m17_rx.h src/receive.h experiments/m17/m17.mk
	@mkdir -p $(BUILD)
	arm-none-eabi-gcc $(ARM) -DFM100_RX_OBSERVER -DARM_TEST -Isrc -Iexperiments/m17 -ffunction-sections -nostdlib -Wl,--gc-sections,-Ttext=0x180000,--defsym=rx_filter=0x5079c $(filter %.c,$^) -o $@ -lc -lgcc

m17: $(BUILD)/m17-host $(BUILD)/m17.elf $(BUILD)/app.bin
	$(PY) experiments/m17/m17.py $^
