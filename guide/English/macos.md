# 🍎 macOS

[⬅️ Installation](install.md)

The build runs on Linux (`x86_64`), so on macOS `get-hakios.sh` builds the images inside a `linux/amd64` Docker or Podman container (in a case-sensitive Linux volume) and then installs them onto the tablet directly from macOS with `adb` and `fastboot`. No USB passthrough is needed.

## What you need

- A Mac (Apple Silicon or Intel) with [Homebrew](https://brew.sh)
- About 80 GB of free disk space and 16 GB of memory recommended
- [Docker Desktop](https://www.docker.com/products/docker-desktop/) (or Podman)

## 1. Install the tools

macOS ships BSD versions of `realpath`, `stat`, `sed`, `cmp`, and bash 3.2. Install the GNU tools, bash, `flock`, and Android platform tools with Homebrew:

```sh
brew install bash coreutils gnu-sed diffutils flock
brew install --cask android-platform-tools
```

## 2. Configure Docker Desktop

Open **Docker Desktop → Settings → Resources** and make sure the container has enough room for the build:

- **Virtual disk limit**: at least **80 GB** (the first build downloads a ~10 GB IPSW and unpacks it inside a Linux volume)
- **Memory limit**: at least **8 GB** (12 GB if available)
- On Apple Silicon, keep **Use Rosetta for x86_64/amd64 emulation** enabled under **Settings → General**

Click **Apply & Restart**.

## 3. Build and install

Run the installer with Homebrew's bash (and `caffeinate -i` so the Mac does not sleep during the build or flash):

**Apple Silicon**

```sh
caffeinate -i bash -c 'curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | /opt/homebrew/bin/bash'
```

**Intel Mac**

```sh
caffeinate -i bash -c 'curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | /usr/local/bin/bash'
```

If you already cloned the repository, you can run it directly (it re-executes itself with Homebrew bash):

```sh
caffeinate -i bash get-hakios.sh
```

The first build takes 30 to 60 minutes. Finished images are copied to `~/hakios/out` and verified against `SHA256SUMS.txt`, after which the script guides you through installing onto the tablet directly from macOS.

> [!CAUTION]
> Connect the tablet directly to a port on the Mac (not through a USB hub) and keep it plugged in until the installation finishes.

## Updating or installing later

To install or update using images already built in `out/`:

```sh
bash ~/hakios/get-hakios.sh --install-only
```

To restore the stock partitions or remove a DSU installation, `scripts/hakios-restore.sh` works directly on macOS as well.

## Cleaning up the build volume

After installing, the Docker volume holding intermediate build files (~50 GB) can be removed without affecting `~/hakios/out` or your partition backups:

```sh
docker volume rm hakios-build-work
```
