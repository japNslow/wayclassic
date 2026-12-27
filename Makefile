.PHONY: all cli display guest test clean

NDK ?= $(shell ls -d $(HOME)/Android/Sdk/ndk/* 2>/dev/null | sort -V | tail -n 1)
NDK_CLANG := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin/clang
ARM_FLAGS := --target=armv7a-linux-androideabi21 -march=armv7-a -mthumb -Os -fPIC -shared \
	-Wl,--hash-style=sysv -Wl,-z,norelro -Wl,--build-id=none

all: cli display guest

cli:
	cargo build --release

display:
	@mkdir -p build
	gcc -O2 -Wall -Wextra display/wayclassic_display.c -o build/wayclassic-display $$(pkg-config --cflags --libs sdl2)

guest:
	@mkdir -p build/guest
	@if [ -x "$(NDK_CLANG)" ]; then \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,libwc_ashmem.so guest/wc_ashmem.c -o build/guest/libwc_ashmem.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,libwc_shim.so guest/wc_shim.c -o build/guest/libwc_shim.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,gralloc.default.so guest/gralloc_wc.c -o build/guest/gralloc.wayclassic.so -lc && \
		echo "Built ARMv7 guest libraries in build/guest/"; \
	else \
		echo "Skipping ARMv7 guest build (Android NDK not found; set NDK=/path/to/ndk)"; \
	fi

test:
	cargo test

clean:
	cargo clean
	rm -rf build
