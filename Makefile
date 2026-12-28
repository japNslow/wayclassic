.PHONY: all cli display binderd guest test clean

NDK ?= $(shell ls -d $(HOME)/Android/Sdk/ndk/* 2>/dev/null | sort -V | tail -n 1)
NDK_CLANG := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin/clang
ARM_FLAGS := --target=armv7a-linux-androideabi21 -march=armv7-a -mthumb -Os -fPIC -shared \
	-Wl,--hash-style=sysv -Wl,-z,norelro -Wl,--build-id=none
ARM64_FLAGS := --target=aarch64-linux-android21 -Os -fPIC -shared \
	-Wl,-z,norelro -Wl,--build-id=none

all: cli display binderd guest

cli:
	cargo build --release

display:
	@mkdir -p build
	gcc -O2 -Wall -Wextra display/wayclassic_display.c -o build/wayclassic-display $$(pkg-config --cflags --libs sdl2)

binderd:
	@mkdir -p build
	gcc -O2 -Wall -Wno-unused-function binderd/binderd.c -o build/wayclassic-binderd

guest:
	@mkdir -p build/guest/arm build/guest/arm64
	@if [ -x "$(NDK_CLANG)" ]; then \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,libwc_ashmem.so guest/wc_ashmem.c -o build/guest/arm/libwc_ashmem.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,libwc_shim.so guest/wc_shim.c -o build/guest/arm/libwc_shim.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Ibinderd -Wl,-soname,libwc_binder32.so guest/wc_binder32.c -o build/guest/arm/libwc_binder32.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,gralloc.default.so guest/gralloc_wc.c -o build/guest/arm/gralloc.wayclassic.so -ldl -lc && \
		$(NDK_CLANG) $(ARM_FLAGS) -Wl,-soname,hwcomposer.default.so guest/hwcomposer_wc.c -o build/guest/arm/hwcomposer.wayclassic.so -lc && \
		$(NDK_CLANG) --target=armv7a-linux-androideabi21 -march=armv7-a -mthumb -Os -fPIE -pie -Wl,--hash-style=sysv guest/wc_healthd.c -o build/guest/arm/wc_healthd -lc && \
		$(NDK_CLANG) $(ARM64_FLAGS) -Wl,-soname,libwc_ashmem.so guest/wc_ashmem.c -o build/guest/arm64/libwc_ashmem.so -ldl -lc && \
		$(NDK_CLANG) $(ARM64_FLAGS) -Wl,-soname,libwc_shim.so guest/wc_shim.c -o build/guest/arm64/libwc_shim.so -ldl -lc && \
		$(NDK_CLANG) $(ARM64_FLAGS) -Wl,-soname,gralloc.default.so guest/gralloc_wc.c -o build/guest/arm64/gralloc.wayclassic.so -ldl -lc && \
		$(NDK_CLANG) $(ARM64_FLAGS) -Wl,-soname,hwcomposer.default.so guest/hwcomposer_wc.c -o build/guest/arm64/hwcomposer.wayclassic.so -lc && \
		echo "Built ARM32 + ARM64 guest libraries in build/guest/{arm,arm64}/"; \
	else \
		echo "Skipping guest build (Android NDK not found; set NDK=/path/to/ndk)"; \
	fi

test:
	cargo test

clean:
	cargo clean
	rm -rf build
