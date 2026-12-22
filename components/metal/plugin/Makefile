CXX       ?= c++
CXXFLAGS  ?= -O2 -g
override CXXFLAGS += -std=c++17 -Wall -Wextra -Werror -Iinclude -Iout/gen
SAN       ?=
ifneq ($(SAN),)
override CXXFLAGS += -fsanitize=$(SAN) -fno-omit-frame-pointer
endif
HOSTOUT   = out/host$(if $(SAN),-$(SAN))
.DEFAULT_GOAL := test

HAKIOS    ?= $(if $(wildcard ../../../kernel/env.sh),../../..,$(if $(wildcard ../xnu/apply.sh),..,../workspace))
XNUDEPS   ?= $(abspath $(HAKIOS))/xnu-deps
IOS_ARCH  ?= arm64
-include tools/kernels.mk
-include tools/compiler.mk
ifneq ($(strip $(MESA)),)
override CXXFLAGS += -DHAKIOS_METAL_MESA $(HAKIOS_METAL_MESA_CXXFLAGS)
HOSTLIBS  += $(HAKIOS_METAL_MESA_LIBS)
HOSTOUT   = out/host-mesa$(if $(SAN),-$(SAN))
endif
SDK       ?= $(abspath $(firstword $(wildcard $(THEOS)/sdks/iPhoneOS16.5.sdk $(HAKIOS)/xnu-deps/theos-mac/sdks/iPhoneOS16.5.sdk $(HOME)/theos/sdks/iPhoneOS16.5.sdk)))
ifeq ($(shell uname),Darwin)
IOS_CXX   ?= xcrun clang++ -arch arm64 -isysroot $(SDK) -miphoneos-version-min=16.0
IOS_AR    ?= ar rcs
else
IOS_CXX   ?= $(XNUDEPS)/host/bin/xnu-clang++ -arch $(IOS_ARCH) -isysroot $(SDK) -miphoneos-version-min=16.0
IOS_AR    ?= llvm-ar --format=darwin rcs
endif

CORE      = src/pm4.cpp src/gpu.cpp src/command.cpp src/compute.cpp src/texture.cpp src/render.cpp src/link.cpp src/compiler.cpp src/metallib.cpp src/c_api.cpp src/boot_args.cpp
BOOT_ARGS_HEADERS = include/hakios-metal/boot_args.h src/boot_args.hpp
CACHE_HEADERS = src/cache_compile_lock.hpp
HOST      = $(CORE) src/fake_gpu.cpp
TESTS     = $(wildcard tests/*_test.cpp) tests/main.cpp

.PHONY: test tsan asan check ios darwin clean sweep

$(HOSTOUT)/tests: $(HOST) $(TESTS) $(BOOT_ARGS_HEADERS) $(CACHE_HEADERS) $(wildcard include/hakios-metal/*.hpp) $(wildcard tests/fixtures/*.hpp) tests/test.hpp plugin/ca_paths.c plugin/ca_paths.h plugin/ycbcr_gpu.h out/gen/ycbcr_bc.h ../../../drivers/iokit/AdrenoPresent.h \
		$(if $(strip $(MESA)),$(MESA_BUILD)/src/compiler/air/libair.a)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -pthread -o $@ $(HOST) $(TESTS) $(HOSTLIBS)

$(HOSTOUT)/sweep: tools/sweep.cpp $(HOST) $(BOOT_ARGS_HEADERS) $(CACHE_HEADERS) $(wildcard include/hakios-metal/*.hpp) \
		$(if $(strip $(MESA)),$(MESA_BUILD)/src/compiler/air/libair.a)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -pthread -o $@ tools/sweep.cpp $(HOST) $(HOSTLIBS)

sweep: $(HOSTOUT)/sweep

AIR_TEST_BC = $(patsubst tests/%.ll,out/host/kernels/%.bc,$(wildcard tests/air_*_test.ll))

out/host/kernels/%_test.bc: tests/%_test.ll
	@mkdir -p $(dir $@)
	$(LLVM_AS) -o $@ $<

test: $(HOSTOUT)/tests $(if $(strip $(MESA)),$(KERNEL_BC) $(AIR_TEST_BC))
	$(HOSTOUT)/tests
	$(HOSTOUT)/tests --a640

tsan:
	$(MAKE) test SAN=thread

asan:
	$(MAKE) test SAN=address

check: test
	plugin/tests/metal-plugin-test.sh
	GPU=1 plugin/tests/metal-plugin-test.sh

ios: out/ios/libhakios-metal.a out/ios/hakios-metal-probe out/gen/ycbcr_bc.h

darwin: ios

IOS_CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Werror
IOS_LIBS     =
ifneq ($(strip $(MESA)),)
IOS_CXXFLAGS += -DHAKIOS_METAL_MESA $(HAKIOS_METAL_IOS_MESA_CXXFLAGS)
IOS_LIBS     += $(HAKIOS_METAL_IOS_MESA_LIBS)
IOS_CACHE_BUILD := $(shell (printf 'hakios-metal-cache-v2\n'; cat $(wildcard $(filter %.a,$(HAKIOS_METAL_IOS_MESA_LIBS))) 2>/dev/null) \
	| (sha256sum 2>/dev/null || shasum -a 256) | cut -c1-24)
ifneq ($(strip $(IOS_CACHE_BUILD)),)
IOS_CXXFLAGS += -DHAKIOS_METAL_CACHE_BUILD='"$(IOS_CACHE_BUILD)"'
endif
endif

out/ios/libhakios-metal.a: $(CORE) $(BOOT_ARGS_HEADERS) $(CACHE_HEADERS) src/fake_gpu.cpp src/iokit_transport.cpp $(wildcard include/hakios-metal/*.hpp)
	@mkdir -p out/ios/obj
	cd out/ios/obj && for f in $(CORE) src/fake_gpu.cpp src/iokit_transport.cpp; do \
		$(IOS_CXX) $(IOS_CXXFLAGS) -I../../../include -c ../../../$$f || exit 1; done
	rm -f $@ && $(IOS_AR) $@ out/ios/obj/*.o

out/ios/hakios-metal-probe: tools/probe.cpp out/ios/libhakios-metal.a $(wildcard tests/fixtures/*.hpp) \
		$(if $(strip $(MESA)),$(IOS_MESA_BUILD)/src/compiler/air/libair.a)
	$(IOS_CXX) $(IOS_CXXFLAGS) -Iinclude -o $@ tools/probe.cpp out/ios/libhakios-metal.a $(IOS_LIBS) \
		-framework IOKit -framework CoreFoundation -framework IOSurface

out/ios/hakios-metal-tests: tests/main.cpp tests/render_test.cpp tests/test.hpp out/ios/libhakios-metal.a $(wildcard tests/fixtures/*.hpp)
	$(IOS_CXX) $(IOS_CXXFLAGS) -Iinclude -Itests -o $@ tests/main.cpp tests/render_test.cpp out/ios/libhakios-metal.a $(IOS_LIBS) \
		-framework IOKit -framework CoreFoundation -framework IOSurface

out/gen/ycbcr_bc.h: out/host/kernels/ycbcr_vs.bc out/host/kernels/ycbcr_fs.bc tools/bc-c-array.py
	@mkdir -p $(dir $@)
	python3 -I tools/bc-c-array.py hm_ycbcr_vs_bc=out/host/kernels/ycbcr_vs.bc hm_ycbcr_fs_bc=out/host/kernels/ycbcr_fs.bc > $@

tests/fixtures/%_bc.hpp: out/host/kernels/%.bc tools/bc-header.py
	python3 -I tools/bc-header.py $< $* > $@

clean:
	rm -rf out
