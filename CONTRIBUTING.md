# Contributing

Bug reports, fixes and translations are welcome. Questions and help with installing belong in [Telegram](https://t.me/ipadosnabu).

## Sending a change

1. Fork the repository and branch from `27.2`. iPadOS 18.6.2 lives in `18.6.2-wip`.
2. Make one logical change per commit. Start the subject with the part you changed, for example `wifi: ...` or `docs: ...`.
3. Run the checks:

   ```sh
   make check
   make -C components/metal/plugin test
   kernel/verify.sh
   kernel/syntax-check.sh
   ```

4. Open a pull request and say what you tested. "It compiles", "the host tests pass" and "it works on the tablet" are three different things.

[Building from source](Documentation/building.md), [writing a driver](Documentation/writing-a-driver.md) and the rest of the [technical documentation](Documentation/README.md) help you get started.

## What must never be committed

- Anything from Apple: IPSW files, system images, frameworks, shaders, SDKs or parts of them
- Build results: `.img`, `.apfs`, `.efi`, `.apk` and the like
- Personal data: serial numbers, Wi-Fi names and passwords, backups of a tablet's partitions, full logs

The tablet's vendor firmware in `firmware/nabu/` is the only exception for binary files. Do not add to it without asking first.

`tools/check-publishable.sh` looks for these in your tree.
