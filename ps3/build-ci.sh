#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
classic_url=https://github.com/bucanero/ps3toolchain/releases/download/ubuntu-latest-fad3b5fb/ps3dev-ubuntu-latest-2020-08-31.tar.gz
classic_sha256=bc411294771a9a17ce70941e935b26ec9567654a075c545da1c0d7898b3892d3
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT

# Use the PS3Aqua compiler for all application objects. The legacy PPU
# compiler is needed only when the Makefile builds the pinned HEN runtime.
export PS3DEV=/usr/local/ps3dev
export PSL1GHT=$PS3DEV
export PATH="$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PATH"
unset LD
ppu-gcc --version

archive="${PS3_CLASSIC_ARCHIVE:-$scratch/classic.tar.gz}"
if [[ -z ${PS3_CLASSIC_ARCHIVE:-} ]]; then
    curl --fail --silent --show-error --location --retry 3 "$classic_url" -o "$archive"
fi
printf '%s  %s\n' "$classic_sha256" "$archive" | sha256sum --check
tar -xzf "$archive" -C "$scratch" --no-same-owner ps3dev/ppu
classic="$scratch/ps3dev"
if [[ $("$classic/ppu/bin/ppu-gcc" -dumpfullversion) != 7.2.0 ]]; then
    echo 'Expected PPU GCC 7.2.0 for the HEN runtime.' >&2
    exit 1
fi

jobs=$(nproc)
make -j "$jobs" BUILD=build/ci/cfw
make -j "$jobs" hen HEN_BUILD=build/ci/hen HEN_PS3DEV="$classic"

artifacts=build/ci/artifacts
install -D -m 644 build/ci/cfw/iperf3.pkg "$artifacts/iperf3-cfw.pkg"
install -D -m 644 build/ci/hen/iperf3.gnpdrm.pkg "$artifacts/iperf3-hen.pkg"
install -D -m 644 build/ci/cfw/iperf3.fake.self "$artifacts/iperf3-dex.fake.self"
(
    cd "$artifacts"
    sha256sum iperf3-cfw.pkg iperf3-hen.pkg iperf3-dex.fake.self > SHA256SUMS
)
