# hakios-metal

The Metal driver for the Adreno GPU, written in C++. It implements Metal's command model directly on the
kernel's GPU service (`HakiosGPU`), without Vulkan or Mesa's drivers in between. Mesa is used only as a compiler
(AIR → NIR → ir3) and as the reference for the hardware's registers and packets.

It comes from the Metal driver of the original [HakiOS XNU kernel](https://github.com/oosexgang/hakios-xnu-kernel)
project and now targets the Xiaomi Pad 5's Adreno 640 (see [Adreno 640](../../../Documentation/adreno-a640.md)).

## Architecture

```
 Metal program / CoreAnimation
   |  MTLDevice, queues, command buffers, blit/compute/render encoders, pipelines
   v
 plugin/HakiosMetal.m, plugin/HakiosMetalCA.m   the Metal plug-in bundle (HakiosMetal) and CoreAnimation glue
   |  C API (include/hakios-metal/hakios_metal.h)
   v
 command    queues, command buffers, blits        -> PM4 packets (pm4)
 compute    a Kernel over a grid                  -> registers and packets (a6xx)
 render     a linked vertex + fragment Program    -> sysmem or GMEM passes, draws, CCU and cache flushes
 compiler   AIR -> NIR -> ir3 inside the process (with MESA=1)
   v
 gpu        GEM buffers, submissions, fences
   v
 transport  iokit_transport.cpp on the tablet  |  fake_gpu.cpp in the tests
   v
 kernel HakiosGPU service -> Adreno 640
```

## Parts

Headers are in `include/hakios-metal/`, implementations in `src/`.

| Part | What it does |
|---|---|
| `pm4` | Command-processor packets (type 4 and type 7 with parity bits) |
| `a6xx` | Registers, packet words and buffer/texture/image/sampler descriptors under Mesa's names |
| `device_profile` | Per-chip facts (A640: GMEM size, CCU and SP counts, preload units) selected before a queue is created |
| `gpu` | GEM buffers, submissions and fences through the msm-style requests the kernel driver answers |
| `command` | `CommandQueue`, `CommandBuffer` (Metal's states, completion handlers in commit order, `waitUntilCompleted`), GPU copies and fills |
| `compute` | Compute dispatch with driver params, pushed constants, storage images, sampled textures and samplers |
| `texture` | 2D textures laid out like Mesa's `fdl6_layout`, usable as render targets |
| `render`, `link` | Render pipelines: two linked stages (a port of `ir3_link_shaders`) drawn into colour and depth targets |
| `kernel`, `tools/kernels/` | Kernels as the dispatch registers want them, and the project's own test kernels as ir3 text and AIR |
| `compiler` | The in-process compiler (AIR to NIR by the HakiOS front end, NIR to ir3 by Mesa); a refusal by name when built without it |
| `metallib` | `.metallib` parsing: thin and universal (AIR64 slice), every offset checked |
| `c_api` | The C interface the plug-in uses: device, buffers, textures, samplers, libraries, queues, command buffers |
| `fake_gpu` | A strict GPU model for the tests: packets are interpreted, and bad parity, overruns, unknown opcodes or addresses outside every buffer are faults |

The fake GPU does not execute shader instructions: a dispatch it accepts is well formed and touches only memory
the GPU was given. Whether the GPU actually runs it is checked on the tablet with the probe.

Feature requests the driver does not implement are refused by name rather than approximated.

## Build and test

```sh
make test          # tests against the fake GPU (macOS or Linux)
make tsan          # the same under ThreadSanitizer
make asan          # ... and AddressSanitizer
make test MESA=1   # with the compiler linked in, against a host build of Mesa (tools/mk-mesa-host.sh)
make ios           # out/ios/libhakios-metal.a and the probe, for arm64e
make check         # the tests, then the plug-in on a Mac
```

`darwin/userland/metal.sh` builds the plug-in bundle for the system image, with the compiler
(`tools/mk-mesa.sh`). On Linux `make ios` uses the Darwin cross-compiler from the kernel build dependencies and
archives with `llvm-ar --format=darwin`, since Apple's linker does not read GNU archives.

Fixtures: `make fixtures` assembles `tools/kernels/*.asm` into `tests/fixtures/` with `tools/ir3-kernel.cc`
against a Mesa host build (`MESA_SRC=`, `MESA_BUILD=`); `make air-fixtures` compiles `tools/kernels/*.ll` with an
`ir3_compiler` carrying `tools/mesa/ir3-dump.patch`. `python3 -I tools/check-a6xx.py DIR` compares every constant
in `a6xx.hpp` with the headers Mesa generates in `DIR`.

## On the tablet

`hakios-metal-probe` (`tools/probe.cpp`) runs on the real GPU what the tests run on the fake one, one line per
check, then the checks only real hardware can answer: compute kernels, blits, and draws into canary-filled targets
whose every pixel is verified. Each line prints the command buffer's GPU time and the fault count.

- `--metallib FILE FUNCTION` compiles a function from a `.metallib` on the device and runs it over canary-filled
  buffers.
- `--bisect` runs the minimal dispatch and draw streams with each part switched off in turn, to find the packet
  that hangs the GPU.
- `--recover` hangs the GPU on purpose to test recovery.

Run it with `gpu_recover=1`: a dispatch that never finishes is found only by the wait's timeout, and recovery
resets the GPU in about a tenth of a second so the probe can report which line hung.

## License

MIT (see `LICENSE`). The values that describe the Adreno hardware are taken from and checked against
[Mesa](https://gitlab.freedesktop.org/mesa/mesa) (MIT); see `NOTICE`.
