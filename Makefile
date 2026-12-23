CC ?= cc
CFLAGS ?= -O2
SRC := $(filter-out gui/main_linux.c gui/main_host.c,$(wildcard gui/*.c))
HEADERS := $(wildcard gui/*.h gui/*.inc)
LIBS := -ljpeg -lm -lpthread
.PHONY: preview check initramfs run
preview: build/gui-host gui/cjk16.bin
	./build/gui-host --app none --lang zh --w 1024 --h 640 --out build --snap home

gui/cjk16.bin: scripts/builtin-cjk.py gui/ui_type.inc
	python3 scripts/builtin-cjk.py

build/gui-host: gui/main_host.c $(SRC) $(HEADERS)
	mkdir -p build
	$(CC) $(CFLAGS) -DHMH_HOST -Igui -o $@ $< $(SRC) $(LIBS)

build/hmh-gui: gui/main_linux.c $(SRC) $(HEADERS)
	mkdir -p build
	$(CC) $(CFLAGS) -static -Igui -o $@ $< $(SRC) $(LIBS)

check: preview
	./build/gui-host --app clock --w 1024 --h 640 --out build --snap clock
	python3 scripts/check.py

initramfs: build/hmh-gui gui/cjk16.bin
	BUSYBOX="$(BUSYBOX)" sh scripts/rootfs.sh

run: initramfs
	qemu-system-x86_64 -m 256M -nic none -vga std -kernel "$(KERNEL)" -initrd build/rootfs.cpio.gz -append "console=ttyS0 console=tty0 vga=0x317 quiet" -serial stdio
