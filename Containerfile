FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential clang-19 llvm-19 lld-19 python3 python3-venv python3-pip \
    meson ninja-build pkg-config p7zip-full adb fastboot libssl-dev git curl unzip zip zstd \
    nasm acpica-tools device-tree-compiler cmake flex bison gawk autoconf automake \
    texinfo uuid-dev zlib1g-dev cpio ca-certificates libncurses-dev file gpg && \
    pkg-config --version && \
    curl -fsSL --retry 3 https://apt.llvm.org/llvm-snapshot.gpg.key -o /tmp/llvm.asc && \
    fingerprint=$(gpg --batch --show-keys --with-colons /tmp/llvm.asc | awk -F: '$1 == "fpr" {print $10; exit}') && \
    test "$fingerprint" = 6084F3CF814B57C1CF12EFD515CF4D18AF4F7421 && \
    install -d /etc/apt/keyrings && install -m 644 /tmp/llvm.asc /etc/apt/keyrings/hakios-llvm.asc && rm -f /tmp/llvm.asc && \
    echo 'deb [signed-by=/etc/apt/keyrings/hakios-llvm.asc] https://apt.llvm.org/noble/ llvm-toolchain-noble-23 main' > /etc/apt/sources.list.d/hakios-llvm.list && \
    apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends clang-23 && \
    rm -rf /var/lib/apt/lists/*
RUN curl -fL --retry 3 https://ftpmirror.gnu.org/gnu/make/make-4.4.1.tar.gz -o /tmp/make.tar.gz && \
    echo 'dd16fb1d67bfab79a72f5e8390735c49e3e8e70b4945a15ab1f81ddb78658fb3  /tmp/make.tar.gz' | sha256sum -c --quiet - && \
    tar -xzf /tmp/make.tar.gz -C /tmp && \
    cd /tmp/make-4.4.1 && ./configure --prefix=/usr/local --disable-nls && \
    make -j"$(nproc)" && make install && rm -rf /tmp/make.tar.gz /tmp/make-4.4.1
ENV PATH=/usr/lib/llvm-23/bin:/usr/lib/llvm-19/bin:/usr/local/bin:$PATH
WORKDIR /workspace
