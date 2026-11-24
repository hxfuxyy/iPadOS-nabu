ifeq ($(origin MESA_INC), undefined)
include tools/kernels.mk
endif

HAKIOS_METAL_MESA_CXXFLAGS = $(MESA_DEFS) $(MESA_INC) -isystem $(MESA_SRC)/src/compiler/air
HAKIOS_METAL_MESA_LIBS = -Wl,--start-group $(MESA_BUILD)/src/compiler/air/libair.a $(MESA_ARCHIVES) -Wl,--end-group -lz -lm -pthread

IOS_MESA_ROOT  ?= $(XNUDEPS)/build/mesa
IOS_MESA_SRC   ?= $(IOS_MESA_ROOT)/mesa-25.0.7
IOS_MESA_BUILD ?= $(IOS_MESA_ROOT)/build-$(IOS_ARCH)

ifeq ($(origin IOS_MESA_DEFS), undefined)
IOS_MESA_DEFS := $(shell grep -s -m1 -A4 '^build src/freedreno/ir3/libfreedreno_ir3.a.p/ir3.c.o:' $(IOS_MESA_BUILD)/build.ninja \
	| grep -m1 ' ARGS = ' | tr ' ' '\n' | grep '^-D' | tr '\n' ' ')
ifeq ($(strip $(IOS_MESA_DEFS))$(strip $(MESA)),1)
ifneq ($(filter ios darwin ios-compiler-smoke,$(MAKECMDGOALS)),)
$(warning tools/compiler.mk: no -D set for the iOS Mesa build in $(IOS_MESA_BUILD)/build.ninja (not built, or XNUDEPS unset?); make ios MESA=1 will not compile)
endif
endif
endif

IOS_MESA_INC = \
	-isystem $(IOS_MESA_SRC)/src -isystem $(IOS_MESA_SRC)/include \
	-isystem $(IOS_MESA_SRC)/src/freedreno -isystem $(IOS_MESA_SRC)/src/freedreno/common \
	-isystem $(IOS_MESA_SRC)/src/compiler -isystem $(IOS_MESA_SRC)/src/compiler/nir \
	-isystem $(IOS_MESA_SRC)/src/compiler/air \
	-isystem $(IOS_MESA_SRC)/src/gallium/include \
	-isystem $(IOS_MESA_BUILD)/src -isystem $(IOS_MESA_BUILD)/src/compiler -isystem $(IOS_MESA_BUILD)/src/compiler/nir \
	-isystem $(IOS_MESA_BUILD)/src/freedreno -isystem $(IOS_MESA_BUILD)/src/freedreno/common \
	-isystem $(IOS_MESA_BUILD)/src/freedreno/isa

HAKIOS_METAL_IOS_MESA_CXXFLAGS = $(IOS_MESA_DEFS) $(IOS_MESA_INC)
HAKIOS_METAL_IOS_MESA_LIBS = $(IOS_MESA_BUILD)/src/compiler/air/libair.a $(addprefix $(IOS_MESA_BUILD)/,$(MESA_ARCHIVE_PATHS)) -lz -lm

HAKIOS    ?= ../workspace
XNUDEPS   ?= $(abspath $(HAKIOS))/xnu-deps
IOS_ARCH  ?= arm64
SDK       ?= $(abspath $(firstword $(wildcard $(THEOS)/sdks/iPhoneOS16.5.sdk $(HAKIOS)/xnu-deps/theos-mac/sdks/iPhoneOS16.5.sdk $(HOME)/theos/sdks/iPhoneOS16.5.sdk)))
IOS_CXX   ?= $(XNUDEPS)/host/bin/xnu-clang++ -arch $(IOS_ARCH) -isysroot $(SDK) -miphoneos-version-min=16.0

.PHONY: compiler-smoke ios-compiler-smoke

out/host/compiler-smoke: tools/compiler-smoke.cc tools/compiler.mk tools/kernels.mk
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -g -Iinclude $(HAKIOS_METAL_MESA_CXXFLAGS) -o $@ tools/compiler-smoke.cc $(HAKIOS_METAL_MESA_LIBS)

compiler-smoke: out/host/compiler-smoke out/host/kernels/fill_id.bc
	out/host/compiler-smoke --chip-id $(CHIP_ID) out/host/kernels/fill_id.bc

out/ios/compiler-smoke: tools/compiler-smoke.cc tools/compiler.mk tools/kernels.mk
	@mkdir -p $(dir $@)
	$(IOS_CXX) -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude $(HAKIOS_METAL_IOS_MESA_CXXFLAGS) -o $@ tools/compiler-smoke.cc $(HAKIOS_METAL_IOS_MESA_LIBS)

ios-compiler-smoke: out/ios/compiler-smoke
	file $<
