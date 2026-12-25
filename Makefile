CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -O2 -ffp-contract=off
CFLAGS += -I base/include

build/test_sysex: tests/test_sysex.c firmware/an1x/an1x_sysex.c firmware/an1x/an1x_sysex.h firmware/an1x/an1x_voice.h
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x tests/test_sysex.c firmware/an1x/an1x_sysex.c -o $@

ENGINE_SRC = firmware/engine/fm1anx_engine.c firmware/engine/fm1anx_fx.c firmware/engine/fm1anx_perf.c firmware/an1x/an1x_sysex.c firmware/an1x/an1x_init.c
ENGINE_HDR = firmware/engine/fm1anx_engine.h firmware/engine/fm1anx_fx.h firmware/engine/fm1anx_perf.h firmware/engine/fm1anx_dsp.h firmware/an1x/an1x_voice.h

build/render: tests/render.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/render.c $(ENGINE_SRC) -lm -o $@

render: build/render

build/test_osc: tests/test_osc.c firmware/engine/fm1anx_engine.c firmware/engine/fm1anx_engine.h firmware/engine/fm1anx_dsp.h
	@mkdir -p build
	$(CC) $(CFLAGS) -D_DEFAULT_SOURCE -I firmware/an1x -I firmware/engine tests/test_osc.c -lm -o $@

build/test_perf: tests/test_perf.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/test_perf.c $(ENGINE_SRC) -lm -o $@

build/test_dsp: tests/test_dsp.c firmware/engine/fm1anx_engine.c $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/test_dsp.c -lm -o $@

test: build/test_sysex build/test_osc build/test_dsp build/test_perf build/test_ui build/test_presets build/test_cores
	./build/test_sysex
	./build/test_osc
	./build/test_dsp
	./build/test_perf
	./build/test_ui
	./build/test_presets
	./build/test_cores

clean:
	rm -rf build

.PHONY: test clean render

build/reso_demo: tests/reso_demo.c firmware/engine/fm1anx_engine.c firmware/engine/fm1anx_engine.h
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/reso_demo.c firmware/engine/fm1anx_engine.c -lm -o $@

UI_SRC = firmware/ui/fm1anx_ui.c firmware/ui/fm1anx_fmt.c firmware/ui/fm1anx_fedraw.c
build/test_ui: tests/test_ui.c $(UI_SRC) firmware/ui/fm1anx_ui.h $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -Ifirmware/an1x -Ifirmware/engine -Ifirmware/ui -o $@ tests/test_ui.c $(UI_SRC) $(ENGINE_SRC) -lm

build/gen_presets: tests/gen_presets.c firmware/an1x/an1x_sysex.c firmware/an1x/an1x_init.c
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x tests/gen_presets.c firmware/an1x/an1x_sysex.c firmware/an1x/an1x_init.c -o $@

build/bank_levels: tests/bank_levels.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/bank_levels.c $(ENGINE_SRC) -lm -o $@

build/test_presets: tests/test_presets.c firmware/an1x/an1x_presets.c firmware/an1x/an1x_presets.h $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/test_presets.c firmware/an1x/an1x_presets.c $(ENGINE_SRC) -lm -o $@

build/demo: tests/demo.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/demo.c $(ENGINE_SRC) -lm -o $@

build/song: tests/song.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/song.c $(ENGINE_SRC) -lm -o $@

.PHONY: test-cores
test-cores: build/test_cores
	./build/test_cores

build/test_cores: tests/test_cores.c firmware/an1x/an1x_presets.c $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -std=c11 -pthread -I firmware/an1x -I firmware/engine tests/test_cores.c firmware/an1x/an1x_presets.c $(ENGINE_SRC) -lm -o $@

build/trace_fx build/trace_song build/trace_guard: tests/trace_fx.c firmware/engine/fm1anx_trace.h $(ENGINE_SRC) $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -DFM1ANX_FX_TRACE -I firmware/an1x -I firmware/engine tests/trace_fx.c $(if $(filter build/trace_song,$@),-DTRACE_SONG tests/song.c,firmware/an1x/an1x_presets.c) $(ENGINE_SRC) -lm -o $@
build/trace_song: tests/song.c
build/trace_guard: CFLAGS += -DTRACE_EXTRA_HEADROOM
build/trace_fx build/trace_guard: firmware/an1x/an1x_presets.c

build/bench_fx: tests/bench_fx.c firmware/engine/fm1anx_fx.c $(ENGINE_HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x -I firmware/engine tests/bench_fx.c firmware/engine/fm1anx_fx.c -lm -o $@
