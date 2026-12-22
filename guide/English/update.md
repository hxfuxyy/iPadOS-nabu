# 🔄 Update HakiOS

[⬅️ Back to README](../../README.md) · [Install](install.md)

Run the same local builder again to fetch the selected source revision and rebuild changed stages.

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
cd ~/hakios
(cd out && sha256sum -c SHA256SUMS.txt)
```

Back up your DSU data before updating. With the tablet booted into rooted Android, update an existing DSU in place using the locally built image:

```sh
bash scripts/install-dsu.sh --update out/system27-ipad.apfs
```

The update requires the new image to fit within the existing DSU system extents. If it does not fit, back up the data and use the [full installation](install.md). For a new boot image pinned to your existing DSU, obtain its active-slot metadata and calculate the ID with `tools/dsudata-lp-id.py`, then pack with `darwin/tools/mk-hakios-img.py --boot-arg dsudata=1 --boot-arg dsudata_id=HASH` using the local kernel and RAM disk. Use the normal boot image for subsequent boots.

Keep all generated images and local firmware private.
