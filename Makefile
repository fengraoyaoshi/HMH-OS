CC ?= cc
CFLAGS ?= -O2
SRC := $(filter-out gui/main_linux.c gui/main_host.c gui/web.c gui/cdp.c,$(wildcard gui/*.c))
ASM ?= 1
ifeq ($(ASM),1)
SRC += gui/rows_x86.S
GAIN_ASM := media/gain_x86.S
TEMPO_ASM := media/tempo_x86.S
ORIENT_ASM := media/orient_x86.S
PIXEL_FLAGS := -DHMH_ASM
endif
HEADERS := $(wildcard gui/*.h gui/*.inc)
LIBS := -ljpeg -lm -lpthread
.PHONY: preview check initramfs run
preview: build/gui-host gui/cjk16.bin
	./build/gui-host --app none --lang zh --w 1024 --h 640 --out build --snap home

gui/cjk16.bin: scripts/builtin-cjk.py gui/ui_type.inc
	python3 scripts/builtin-cjk.py

build/gui-host: gui/main_host.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

build/hmh-gui: gui/main_linux.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -static -Igui -o $@ $< $(SRC) $(LIBS)

check: preview input-test pixels-test doc-test gain-test tempo-test captions-test orient-test scan-test queue-test radio-test clock-test
	./build/gui-host --app clock --w 1024 --h 640 --out build --snap clock
	python3 scripts/check.py

initramfs: build/hmh-gui gui/cjk16.bin
	BUSYBOX="$(BUSYBOX)" sh scripts/rootfs.sh

run: initramfs
	qemu-system-x86_64 -m 256M -nic none -vga std -kernel "$(KERNEL)" -initrd build/rootfs.cpio.gz -append "console=ttyS0 console=tty0 vga=0x317 quiet" -serial stdio

.PHONY: pixels-test bench
build/pixels-test: tests/pixels.c gui/pixels.h gui/pixels.c gui/rows_x86.S Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Igui -o $@ tests/pixels.c gui/pixels.c $(filter %.S,$(SRC))

pixels-test: build/pixels-test
	./build/pixels-test

bench: build/pixels-test build/gain-test build/scan-test build/orient-test build/queue-test
	./build/pixels-test --bench
	./build/gain-test --bench
	./build/scan-test --bench
	./build/orient-test --bench
	./build/queue-test --bench

.PHONY: desktop-test
build/replay: tests/desktop.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

desktop-test: build/replay gui/cjk16.bin build/display-test build/settings-test
	TZ=UTC ./build/settings-test 640 480
	TZ=UTC ./build/settings-test 1024 640
	TZ=UTC ./build/display-test
	TZ=UTC ./build/replay > build/replay.txt

# The UI remains a static executable. Only the disposable helper uses shared
# codec, HTTP and sound libraries.
.PHONY: FORCE doc-test media media-test wave-preview
build/.graphics: FORCE
	@mkdir -p build
	@echo $(ASM) | cmp -s - $@ || echo $(ASM) >$@

DOC_SRC := gui/gui.c gui/wave_html.c gui/wave_css.c gui/wave_url.c gui/wave_layout.c gui/wave_shade.c gui/wave_canvas.c gui/wave_font.c gui/wave_svg.c gui/pixels.c
build/doc-test: tests/doc.c $(DOC_SRC) $(HEADERS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -DHMH_HOST -Igui -o $@ $< $(DOC_SRC) -lm

doc-test: build/doc-test
	./build/doc-test

# make wave-deps installs into this checkout. Existing system-wide
# installations can still be selected through WAVE_PREFIX and JS_PREFIX.
.PHONY: wave-deps
wave-deps:
	sh scripts/wave-deps.sh

WAVE_PREFIX ?= $(if $(wildcard build/deps/ffmpeg/lib/libavcodec.so),$(abspath build/deps/ffmpeg),/opt/wave)
WAVE_LDFLAGS = -L$(WAVE_PREFIX)/lib -Wl,-rpath-link,$(WAVE_PREFIX)/lib
WAVE_LIBS = -lavformat -lavcodec -lswresample -lswscale -lavutil -lcurl -lasound -lm -lpthread
STREAM_SRC := $(wildcard media/*.c) gui/wave_url.c gui/wave_svg.c gui/wave_html.c gui/wave_css.c $(GAIN_ASM) $(ORIENT_ASM) $(TEMPO_ASM)
STREAM_HEADERS := $(wildcard media/*.h media/*.inc gui/wave_*.inc) gui/wave_wire.h gui/wave_url.h gui/wave_doc.h gui/wave_script.h gui/gui.h
HOST_TEST := -DHMH_HOST -DWAVE_JS_HELPER='"build/hmh-js"' -DWAVE_TEST_ASSETS='"assets/wave"' -DWAVE_HELPER='"build/stream-fixture"'
WAVE_ENV = LD_LIBRARY_PATH="$(WAVE_PREFIX)/lib:$$LD_LIBRARY_PATH" WAVE_TEST_PCM=null
build/hmh-stream build/stream-fixture: $(STREAM_SRC) $(STREAM_HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Igui -I$(WAVE_PREFIX)/include $(if $(filter build/stream-fixture,$@),-DWAVE_TESTING) $(WAVE_LDFLAGS) -o $@ $(STREAM_SRC) $(WAVE_LIBS)

media: build/hmh-stream

build/stream-test: tests/stream.c gui/wave_ipc.c gui/wave_url.c $(STREAM_HEADERS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_TEST) -Igui -o $@ $< gui/wave_ipc.c gui/wave_url.c

build/wave-test: tests/wave_ui.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) $(HOST_TEST) -Igui -o $@ $< $(SRC) $(LIBS)

wave-preview: build/wave-test build/stream-fixture gui/cjk16.bin
	$(WAVE_ENV) ./build/wave-test --preview

media-test: build/stream-test build/stream-fixture build/wave-test gui/cjk16.bin
	$(WAVE_ENV) ./build/stream-test /usr/share/hmh/wave/cover.jpg /usr/share/hmh/wave/ripple.mp4 +/usr/share/hmh/wave/ripple.mp4 /usr/share/hmh/wave/channels.opus
	$(WAVE_ENV) ./build/wave-test

.PHONY: gain-test
build/gain-test: tests/gain.c media/gain.c media/gain.h $(GAIN_ASM) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Imedia -o $@ tests/gain.c media/gain.c $(GAIN_ASM)

gain-test: build/gain-test
	./build/gain-test

.PHONY: js js-test browser-test paint-test
JS_PREFIX ?= $(if $(wildcard build/deps/quickjs/libquickjs.a),$(abspath build/deps/quickjs),/opt/quickjs)
JS_SRC := js/main.c js/restrict.c js/fragment.c gui/wave_html.c gui/wave_css.c gui/wave_url.c
js/dom.inc: js/dom.js scripts/embed-dom.py
	python3 scripts/embed-dom.py

build/hmh-js: $(JS_SRC) js/dom.inc $(HEADERS) Makefile $(JS_PREFIX)/libquickjs.a
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Igui -isystem "$(JS_PREFIX)" -o $@ $(JS_SRC) "$(JS_PREFIX)/libquickjs.a" -lm -lpthread
	strip $@

js: build/hmh-js

build/js-test: tests/script.c gui/wave_ipc.c gui/wave_url.c gui/wave_script.h $(STREAM_HEADERS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_TEST) -Igui -o $@ $< gui/wave_ipc.c gui/wave_url.c

js-test: build/js-test build/hmh-js
	./build/js-test

paint-test: build/wave-test build/stream-fixture gui/cjk16.bin
	$(WAVE_ENV) ./build/wave-test --paint

browser-test: js-test media-test playlist-test
	$(WAVE_ENV) ./build/wave-test --js
	$(WAVE_ENV) ./build/wave-test --tempo
	$(WAVE_ENV) ./build/wave-test --sidecar
	$(WAVE_ENV) ./build/wave-test --notes
	$(WAVE_ENV) ./build/wave-test --tabs
	$(WAVE_ENV) ./build/wave-test --bookmarks
	$(WAVE_ENV) ./build/wave-test --scope

.PHONY: http-test stream-fixtures http-extended
http-test: build/stream-test build/stream-fixture build/wave-test build/hmh-js gui/cjk16.bin
	$(WAVE_ENV) python3 tests/http_fixture.py

stream-fixtures:
	sh scripts/test-streams.sh

http-extended: build/stream-test build/stream-fixture build/wave-test build/hmh-js gui/cjk16.bin stream-fixtures
	$(WAVE_ENV) python3 tests/http_fixture.py build/http-fixtures

.PHONY: captions-test
build/captions-test: tests/captions.c gui/wave_vtt.c gui/wave_vtt.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Igui -o $@ tests/captions.c gui/wave_vtt.c

captions-test: build/captions-test
	./build/captions-test

.PHONY: media-initramfs run-media
media-initramfs: build/hmh-gui gui/cjk16.bin build/hmh-stream build/hmh-js
	strip build/hmh-stream build/hmh-gui
	MEDIA=1 WAVE_PREFIX="$(WAVE_PREFIX)" BUSYBOX="$(BUSYBOX)" sh scripts/rootfs.sh

run-media: media-initramfs
	qemu-system-x86_64 -m 384M -smp 2 -nic user,model=virtio-net-pci -vga std -audiodev wav,id=wave,path=build/output.wav,out.frequency=48000 -device intel-hda -device hda-output,audiodev=wave -kernel "$(KERNEL)" -initrd build/rootfs.cpio.gz -append "console=ttyS0 console=tty0 vga=0x317 quiet hmh.dhcp=1" -serial stdio

.PHONY: orient-test
build/orient-test: tests/orient.c media/orient.c media/orient.h $(ORIENT_ASM) Makefile build/.graphics
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Imedia -o $@ tests/orient.c media/orient.c $(ORIENT_ASM)
orient-test: build/orient-test
	./build/orient-test

.PHONY: scan-test
build/scan-test: tests/scanout.c gui/scanout.c gui/scanout.h gui/gui.h gui/pixels.c gui/pixels.h gui/rows_x86.S Makefile build/.graphics
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Igui -o $@ tests/scanout.c gui/scanout.c gui/pixels.c $(filter %.S,$(SRC))
scan-test: build/scan-test
	./build/scan-test

.PHONY: queue-test
build/queue-test: tests/queue.c gui/wave_ipc.c gui/wave_url.c gui/wave_wire.h gui/wave_url.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHMH_HOST -Igui -o $@ $< gui/wave_ipc.c gui/wave_url.c -lpthread

queue-test: build/queue-test
	./build/queue-test

.PHONY: playlist-test
build/playlist-test: tests/playlist.c media/playlist.c gui/wave_url.c gui/wave_html.c gui/wave_css.c $(STREAM_HEADERS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -Igui -Imedia -I$(WAVE_PREFIX)/include -o $@ $(filter %.c,$^) -lm

playlist-test: build/playlist-test
	./build/playlist-test

.PHONY: tempo-test rate-test
build/tempo-test: tests/tempo.c media/tempo.c media/tempo.h $(TEMPO_ASM) Makefile build/.graphics
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Imedia -o $@ tests/tempo.c media/tempo.c $(TEMPO_ASM) -lm

tempo-test: build/tempo-test
	./build/tempo-test

rate-test: build/stream-test build/stream-fixture
	@set -e; for speed in 50 75 100 125 150 175 200; do \
	    echo speed=$$speed; \
	    $(WAVE_ENV) WAVE_TEST_SPEED=$$speed ./build/stream-test /usr/share/hmh/wave/ripple.mp4 /usr/share/hmh/wave/channels.opus; \
	done

.PHONY: radio-test
build/test-wifi build/test-bt: tests/radio.c gui/wifi.c gui/wifi.h gui/bt.c gui/bt.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(if $(filter build/test-bt,$@),-DTEST_BT) -Igui -o $@ $<

radio-test: build/test-wifi build/test-bt
	./build/test-wifi
	./build/test-bt

.PHONY: guest-test
guest-test: media-initramfs
	python3 scripts/wave-vm.py --check --kernel "$(KERNEL)"
	python3 scripts/wave-vm.py --check --kernel "$(KERNEL)" assets/wave/ripple.mp4 --captions assets/wave/ripple.srt

.PHONY: clock-test
build/clock-test: tests/play_clock.c media/play_clock.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG -Imedia -o $@ $<

clock-test: build/clock-test
	./build/clock-test

.PHONY: input-test
build/input-test: tests/input.c gui/linux_input.inc gui/gui.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wall -UNDEBUG -Igui -o $@ $<

input-test: build/input-test
	./build/input-test


build/display-test: tests/display.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

build/settings-test: tests/settings.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)
