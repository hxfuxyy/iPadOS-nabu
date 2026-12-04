# Tools

Developer tools used by the build, `make check` and CI. User-facing helpers are in [scripts/](../scripts).

| Tool | Purpose |
| --- | --- |
| `boards.py`, `boardfile.py`, `device.py`, `devicetree.py`, `components.py` | Validate device packages (`devices/NAME/board.dts`) and generate the tables the loader, kernel and userland use (`make boards`) |
| `bootargs.py` | Generates the [boot argument reference](../Documentation/boot-args.md) from the kernel sources (`make docs`) |
| `apfs/` | Creates and inspects the APFS images used by the port |
| `mk-nt36523-fw.py` | Generates the touch firmware header from your own tablet's firmware |
| `stage-wcn3990-fw.py` | Stages the modem (MSS) and WLAN firmware into an image root |
| `qupclocks.py` | Derives a serial engine's clocks for a board file from Linux's clock driver |
| `defconfig.py` | Reads boot arguments from an `arch/arm64/configs` defconfig |
| `dsudata-lp-id.py` | Computes the identity of a DSU's LP metadata ([DSU data volume](../Documentation/dsudata.md)) |
| `identity.py` | Creates and keeps a tablet's identity seed (serial numbers, ECID, addresses) |
| `recording.py` | Turns a screen recording left by the display driver into a video |
| `analyze-userland.sh` | Static analysis of the userland sources with the iOS SDK |
| `mk-libdeflate.sh` | Fetches and checks the pinned libdeflate release |
| `kernel-view.sh` | Lays out the kernel sources at their XNU tree paths for host tests |
| `check-links.py` | Checks that Markdown links and backticked repository paths exist |
| `check-publishable.sh` | Checks that no firmware, Apple files, secrets or private paths are committed |
| `lint.sh` | Shell and Python syntax, shellcheck, and the two checks above (`make lint`) |
| `android/hakios-installer/` | The [Android DSU installer app](android/hakios-installer/README.md) |
