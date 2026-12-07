## What changes

- 

## Target branch

- [ ] `27.2` (iPadOS 27.2 / `24B119`)
- [ ] `18.6.2` (iPadOS 18.6.2 / `22G100`)

## How it was verified

- [ ] `tools/check-publishable.sh` passes
- [ ] `make check` passes
- [ ] `make -C components/metal/plugin test` passes
- [ ] `kernel/verify.sh` and `kernel/syntax-check.sh` pass (if `kernel/` or `drivers/` changed)
- [ ] Booted and tested on Xiaomi Pad 5 (`nabu`)

## Checklist

- [ ] One logical fix per commit
- [ ] No Apple files, vendor firmware, device trees, or build outputs committed
- [ ] Generated docs are up to date (`tools/bootargs.py --check`)
