# Automated checks

`.github/workflows/build.yml` runs on every push and pull request. Its parts run side by side, and what they build is kept as artifacts of the run:

| Job | What it does | Artifact |
|---|---|---|
| `prepare` | nothing in the tree that must not be published | |
| `check` | lint, boards, docs and host tests; Metal host tests; the kernel tree; syntax of the kernel files HakiOS adds | |
| `kernel` | the kernel, with cctools' linker | `kernel` |
| `metal` | HakiosMetal.bundle | `metal` |
| `libraries` | HakiOS' libraries for iPadOS, with `APPLE_ID=0` | `libraries` |
| `uefi` | Mu-Silicium and BootShim, from public sources | `uefi` |
| `loader` | the loader compiles; `hakios.efi` for rEFInd | `refind` |
| `app` | HakiOS Installer and its tests | `app` |
| `system` | the system image from Apple's IPSW builds; not on pull requests | none |
| `package` | everything above with `SHA256SUMS.txt` | `hakios` |

The toolchain that the kernel, Metal, the libraries and the image share is in `.github/actions/darwin-toolchain`.

The system image and `hakios.img` contain Apple's software, so they are not kept. `get-hakios.sh` makes them on your PC.
