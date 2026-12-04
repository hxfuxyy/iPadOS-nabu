# Default wallpaper

The system image builder (`darwin/tools/mkimage26.py`) chooses the wallpaper a fresh installation starts with.
Set it with the `WALLPAPER` environment variable, or the `wallpaper` input of the
[system image workflow](build-workflows.md).

| `WALLPAPER` | First-boot wallpaper |
| --- | --- |
| `os` (default of `scripts/build-all.sh` and CI) | The animated iPadOS 27 hero wallpaper (Mercury poster, `celosia.timeOfDay`) |
| `default` | Apple's legacy iPad default from the IPSW's `DefaultWallpapers~ipad.plist` |
| `yellow`, `green`, `orange`, `red`, `purple`, `blue`, `black` | That colour of the Stripe collection (`mkimage26.py` alone defaults to `yellow`) |

The choice only affects the first configuration. Wallpapers picked later in Settings are kept in the data volume.

## How `os` works

The iPad12,1 IPSW maps its default wallpaper to the legacy iPadOS 17 collection. The iPadOS 27 hero is not a
collection bundle: it is drawn procedurally with Metal by `MercuryPosterExtension.appex`
(`com.apple.MercuryPoster`), which the system chooses depending on the device identity.

With `WALLPAPER=os` the builder checks that Mercury's executable, `Info.plist` and shader libraries are in the
image, then writes the marker file `Library/Wallpaper/.hakios-os-poster` on the system volume. Apple's legacy
mapping is left unchanged. The PosterBoard hook in `components/wallpaper/inject_poster.c` reads the marker and
selects Mercury with `celosia.timeOfDay` for both the Lock Screen and the Home Screen during the initial poster
setup. Rendering and animation stay with Apple's provider. Other modes remove a stale marker.

The marker lives on the root volume because `/private/var` is seeded from the RAM disk at boot, so anything
placed only in the system image's `private/var` is not seen.

Changing the mode needs both a new system image and a new `root26-dsu.apfs`/`hakios.img`, since the hook ships in
the small image. An existing poster database on the data volume takes precedence over the first-boot choice.

## Checks

```sh
python3 -m unittest discover -s darwin/tools -p test_mkimage26.py
```

The tests cover the `os`, `default` and Stripe modes, mode changes, unknown modes, a missing Mercury shader, and
that the builder never writes through hard links into the unpacked IPSW.
