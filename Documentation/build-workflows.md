# Automated checks

`.github/workflows/build.yml` runs on every push and pull request, as one job. A new push cancels the run before it.

1. Nothing in the tree that must not be published.
2. Lint, boards, docs and host tests; Metal host tests; the kernel tree; syntax of the kernel files HakiOS adds; tests of the installer app.
3. `get-hakios.sh --no-install --yes`, the same build as on your PC.

It keeps two artifacts: `kernel-and-loader` with the kernel and `loader.efi`, and `logs`. The images contain Apple's software and are not uploaded.
