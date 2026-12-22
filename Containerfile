FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential clang-19 llvm-19 lld-19 python3 python3-venv python3-pip \
    meson ninja-build p7zip-full adb fastboot libssl-dev git curl unzip zip zstd \
    nasm acpica-tools device-tree-compiler cmake flex bison gawk autoconf automake \
    texinfo uuid-dev zlib1g-dev cpio ca-certificates && rm -rf /var/lib/apt/lists/*
ENV PATH=/usr/lib/llvm-19/bin:$PATH
WORKDIR /workspace
