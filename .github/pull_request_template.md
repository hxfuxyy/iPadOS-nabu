## What changes

- 

## Target branch

- [ ] `27.2` (iPadOS 27.2 / `24B119`)
- [ ] `18.6.2-wip` (iPadOS 18.6.2 / `22G100`)

## How it was verified

- [ ] `tools/check-publishable.sh` passes
- [ ] `make check` passes
- [ ] `make -C components/metal/plugin test` passes
- [ ] `kernel/verify.sh` and `kernel/syntax-check.sh` pass (if `kernel/` or `drivers/` changed)
- [ ] Booted and tested on Xiaomi Pad 5 (`nabu`)

## Checklist

- [ ] One logical fix per commit
- [ ] Nothing from [What must never be committed](https://github.com/hxfuxyy/iPadOS-nabu/blob/27.2/CONTRIBUTING.md#what-must-never-be-committed)
- [ ] Generated docs are up to date (`tools/bootargs.py --check`)
