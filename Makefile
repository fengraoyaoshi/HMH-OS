CC ?= cc
CFLAGS ?= -O2
SRC := $(filter-out gui/main_linux.c gui/main_host.c gui/web.c gui/cdp.c,$(wildcard gui/*.c))
ASM ?= 1
ifeq ($(ASM),1)
SRC += gui/rows_x86.S
PIXEL_FLAGS := -DHMH_ASM
endif
HEADERS := $(sort $(wildcard gui/*.h gui/*.inc))
LIBS := -ljpeg -lm -lpthread
.PHONY: FORCE iso preview check initramfs run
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

check: preview input-test pixels-test scan-test radio-test
	./build/gui-host --app clock --w 1024 --h 640 --out build --snap clock
	python3 scripts/check.py

FETCH ?= build/hmh-fetch
CA_BUNDLE ?= /etc/ssl/certs/ca-certificates.crt
GO ?= go
build/hmh-fetch: cmd/hmh-fetch/main.go cmd/hmh-fetch/apps_linux.go cmd/hmh-fetch/catalog_linux.go cmd/hmh-fetch/cache_linux.go cmd/hmh-fetch/go.mod
	mkdir -p build
	cd cmd/hmh-fetch && CGO_ENABLED=0 GOOS=linux GOARCH=amd64 $(GO) build -trimpath -ldflags='-s -w' -o "$(abspath $@)" .

.PHONY: fetch-test
fetch-test:
	cd cmd/hmh-fetch && $(GO) test ./...

APK_STATIC ?= /sbin/apk.static
build/hmh-xinput: system/xinput.c gui/gui.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Igui -o $@ $< -lXtst -lX11

initramfs: build/hmh-gui gui/cjk16.bin $(FETCH) build/hmh-xinput $(APK_STATIC)
	@echo "Including Downloads with $(FETCH)"
	BUSYBOX="$(BUSYBOX)" APK_STATIC="$(APK_STATIC)" FETCH="$(FETCH)" CA_BUNDLE="$(CA_BUNDLE)" sh scripts/rootfs.sh
	python3 scripts/check-live.py build/rootfs.cpio.gz

run: initramfs
	qemu-system-x86_64 -m 512M -nic user,model=virtio-net-pci -vga std -kernel "$(KERNEL)" -initrd build/rootfs.cpio.gz -append "console=ttyS0 console=tty0 vga=0x317 quiet" -serial stdio

.PHONY: pixels-test bench
build/pixels-test: tests/pixels.c gui/pixels.h gui/pixels.c gui/rows_x86.S Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Igui -o $@ tests/pixels.c gui/pixels.c $(filter %.S,$(SRC))

pixels-test: build/pixels-test
	./build/pixels-test

bench: build/pixels-test build/scan-test
	./build/pixels-test --bench
	./build/scan-test --bench

.PHONY: desktop-test window-test compose-test
build/compose-test: tests/compose.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

compose-test: build/compose-test gui/cjk16.bin
	TZ=UTC ./build/compose-test --verify >build/compose.txt
	TZ=UTC ./build/compose-test --verify --redraw-grab >build/compose-redraw.txt
	cmp build/compose.txt build/compose-redraw.txt

build/window-test: tests/windows.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

window-test: build/window-test gui/cjk16.bin
	TZ=UTC ./build/window-test

build/replay: tests/desktop.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

build/downloads-test: tests/downloads.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(filter-out gui/app_downloads.c,$(SRC)) $(LIBS)

build/software-test: tests/software.c $(SRC) $(HEADERS) Makefile build/.graphics
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -DHMH_HOST -Igui -o $@ $< $(filter-out gui/app_software.c,$(SRC)) $(LIBS)

build/launcher-test: tests/linux_launcher.c gui/linux_launcher.inc Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Igui -o $@ $<

desktop-test: window-test build/replay gui/cjk16.bin build/display-test build/settings-test build/downloads-test build/software-test build/launcher-test
	TZ=UTC ./build/software-test
	./build/launcher-test
	TZ=UTC ./build/downloads-test
	TZ=UTC ./build/settings-test 640 480
	TZ=UTC ./build/settings-test 1024 640
	TZ=UTC ./build/display-test
	TZ=UTC ./build/replay > build/replay.txt

build/.graphics: FORCE
	@mkdir -p build
	@echo $(ASM) | cmp -s - $@ || echo $(ASM) >$@

.PHONY: scan-test
build/scan-test: tests/scanout.c gui/scanout.c gui/scanout.h gui/gui.h gui/pixels.c gui/pixels.h gui/rows_x86.S Makefile build/.graphics
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PIXEL_FLAGS) -Igui -o $@ tests/scanout.c gui/scanout.c gui/pixels.c $(filter %.S,$(SRC))
scan-test: build/scan-test
	./build/scan-test

.PHONY: radio-test
build/test-wifi build/test-bt: tests/radio.c gui/wifi.c gui/wifi.h gui/bt.c gui/bt.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(if $(filter build/test-bt,$@),-DTEST_BT) -Igui -o $@ $<

radio-test: build/test-wifi build/test-bt
	./build/test-wifi
	./build/test-bt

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

iso: initramfs
	KERNEL="$(KERNEL)" sh scripts/iso.sh
