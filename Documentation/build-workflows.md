# Automated checks

`.github/workflows/build.yml` runs on every push and pull request:

| Job | What it does | Artifact |
|---|---|---|
| `prepare` | nothing in the tree that must not be published | |
| `check` | lint, boards, docs and host tests; Metal host tests; the kernel tree; syntax of the kernel files HakiOS adds; tests of the installer app | |
| `get-hakios.sh` | `get-hakios.sh --no-install --yes`, the same build as on your PC | `kernel-and-loader`, `hakios`, `logs` |

`kernel-and-loader` has the kernel and `loader.efi`. `hakios` is everything in `out/`: `hakios.img`, `hakios.xnup`,
`system27-ipad.apfs`, `root26-dsu.apfs` and `SHA256SUMS.txt`.

The images contain Apple's software and anyone can download the artifacts of a public repository, so `hakios` is
encrypted with the repository secret `ARTIFACT_PASSWORD`. Without the secret, as in pull requests from forks, it is
not uploaded. To set it:

```bash
gh secret set ARTIFACT_PASSWORD
```

The artifact holds `hakios-out.zip`, AES-256 with that password. 7-Zip opens it, Windows Explorer and `unzip` do not:

```bash
7z x hakios-out.zip
```
