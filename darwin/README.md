# iPadOS userland

See the [Nabu build guide](../Documentation/building.md) for the iPad12,1 IPSW and image build commands.

- `tools/unpack.sh` extracts the system and cryptexes into the local `IOS` directory.
- `userland/inj26.sh` builds the runtime libraries. `userland/metal.sh` builds the Metal runtime for the Adreno 640.
- `userland/root26-darwin.sh` produces `root26-dsu.apfs`, the small RAM disk that mounts the system image from the Android DSU.
- `tools/mkimage26.py` builds the system APFS image from the unpacked IPSW.
- `tools/mk-hakios-img.py` packages the loader, kernel and small RAM disk for fastboot.

The RAM disk builder copies firmware from `firmware/nabu/fw/`. Use the tablet's GPU firmware (`a630_sqe.fw`, `a640_gmu.bin`, `a640_zap.*`) and DSP firmware (`adsp.mdt`, `adsp.bNN` when using file-based DSP loading). The Novatek firmware is compiled into the kernel separately. Keep these files and the IPSW local.
