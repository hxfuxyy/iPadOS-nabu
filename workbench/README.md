# Host checks

Run `make check` from the repository root with clang, lld, Python 3.11+ and the OpenSSL and zlib development headers. It validates Nabu's board and the boot argument docs, checks the publishable source tree, tests the APFS and boot image tools and the WLAN, QMI, sensor and multimedia wire formats, and builds the UEFI loader. Individual driver fixtures can also be run from this directory on a development machine.
