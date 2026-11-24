MESA_HOST  ?= $(XNUDEPS)/build/mesa-host
MESA_SRC   ?= $(MESA_HOST)/mesa-25.0.7
MESA_BUILD ?= $(MESA_HOST)/build

CHIP_ID    ?= 0x06030500

ifeq ($(origin MESA_DEFS), undefined)
MESA_DEFS := $(shell grep -s -m1 -A4 '^build src/freedreno/ir3/libfreedreno_ir3.a.p/ir3.c.o:' $(MESA_BUILD)/build.ninja \
	| grep -m1 ' ARGS = ' | tr ' ' '\n' | grep '^-D' | tr '\n' ' ')
endif

MESA_INC = \
	-isystem $(MESA_SRC)/src -isystem $(MESA_SRC)/include \
	-isystem $(MESA_SRC)/src/freedreno -isystem $(MESA_SRC)/src/freedreno/common \
	-isystem $(MESA_SRC)/src/compiler -isystem $(MESA_SRC)/src/compiler/nir \
	-isystem $(MESA_SRC)/src/gallium/include \
	-isystem $(MESA_BUILD)/src -isystem $(MESA_BUILD)/src/compiler -isystem $(MESA_BUILD)/src/compiler/nir \
	-isystem $(MESA_BUILD)/src/freedreno -isystem $(MESA_BUILD)/src/freedreno/common \
	-isystem $(MESA_BUILD)/src/freedreno/isa

MESA_ARCHIVE_PATHS = \
	src/freedreno/ir3/libfreedreno_ir3.a \
	src/freedreno/isa/libir3encode.a \
	src/freedreno/isa/libir3decode.a \
	src/compiler/isaspec/libisaspec.a \
	src/compiler/nir/libnir.a \
	src/compiler/libcompiler.a \
	src/freedreno/fdl/libfreedreno_layout.a \
	src/freedreno/common/libfreedreno_common.a \
	src/util/libmesa_util.a \
	src/util/libmesa_util_sse41.a \
	src/util/blake3/libblake3.a \
	src/c11/impl/libmesa_util_c11.a
MESA_ARCHIVES = $(addprefix $(MESA_BUILD)/,$(MESA_ARCHIVE_PATHS))
MESA_LIBS = -Wl,--start-group $(MESA_ARCHIVES) -Wl,--end-group -lz -lm -pthread

KERNEL_ASM      = $(wildcard tools/kernels/*.asm)
KERNEL_FIXTURES = $(patsubst tools/kernels/%.asm,tests/fixtures/%.hpp,$(KERNEL_ASM))

.PHONY: ir3-kernel fixtures

ir3-kernel: out/host/ir3-kernel

out/host/ir3-kernel: tools/ir3-kernel.cc include/hakios-metal/kernel.hpp tools/kernels.mk
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -g -Iinclude $(MESA_DEFS) $(MESA_INC) -o $@ tools/ir3-kernel.cc $(MESA_LIBS)

ifneq ($(wildcard $(MESA_BUILD)/build.ninja),)
tests/fixtures/%.hpp: tools/kernels/%.asm out/host/ir3-kernel
	out/host/ir3-kernel --chip-id $(CHIP_ID) -o $@ $<
endif

fixtures: $(KERNEL_FIXTURES)

LLVM_AS      ?= llvm-as
IR3_COMPILER ?= out/host/ir3_compiler
IR3_CMDLINE_C = $(MESA_SRC)/src/gallium/drivers/freedreno/ir3/ir3_cmdline.c
IR3_CMDLINE_ARGS = $(shell grep -s -m1 -A4 '^build src/gallium/drivers/freedreno/ir3_compiler.p/ir3_ir3_cmdline.c.o:' $(MESA_BUILD)/build.ninja \
	| grep -m1 ' ARGS = ' | sed 's/^ ARGS = //')
IR3_COMPILER_LINK_ARGS = $(shell grep -s -m1 -A4 '^build src/gallium/drivers/freedreno/ir3_compiler:' $(MESA_BUILD)/build.ninja \
	| grep -m1 ' LINK_ARGS = ' | sed 's/^ LINK_ARGS = //')
KERNEL_LL        = $(wildcard tools/kernels/*.ll)
KERNEL_BC        = $(patsubst tools/kernels/%.ll,out/host/kernels/%.bc,$(KERNEL_LL))
KERNEL_AIR_FIXTURES = $(patsubst tools/kernels/%.ll,tests/fixtures/%_air.hpp,$(KERNEL_LL))

out/host/ir3-dump/ir3_cmdline.c: tools/mesa/ir3-dump.patch $(IR3_CMDLINE_C)
	@mkdir -p $(dir $@)
	patch -s -o $@ $(IR3_CMDLINE_C) tools/mesa/ir3-dump.patch

out/host/ir3_compiler: out/host/ir3-dump/ir3_cmdline.c tools/kernels.mk
	@test -n "$(IR3_CMDLINE_ARGS)" || { echo "tools/kernels.mk: no compile line for ir3_cmdline.c in $(MESA_BUILD)/build.ninja"; exit 1; }
	cd $(MESA_BUILD) && $(CC) $(IR3_CMDLINE_ARGS) -c $(abspath $<) -o $(abspath out/host/ir3-dump/ir3_cmdline.o)
	cd $(MESA_BUILD) && $(CXX) -o $(abspath $@) $(abspath out/host/ir3-dump/ir3_cmdline.o) $(IR3_COMPILER_LINK_ARGS)

.PHONY: air-fixtures
.SECONDARY:

out/host/kernels/%.bc: tools/kernels/%.ll
	@mkdir -p $(dir $@)
	$(LLVM_AS) -o $@ $<

ifneq ($(wildcard $(MESA_BUILD)/build.ninja),)
tests/fixtures/%_air.hpp: out/host/kernels/%.bc tools/kernels/%.ll $(IR3_COMPILER)
	$(IR3_COMPILER) --chip-id $(CHIP_ID) -o $@ -s tools/kernels/$*.ll -n $*_air $< > out/host/kernels/$*.listing
endif

air-fixtures: $(KERNEL_AIR_FIXTURES)
