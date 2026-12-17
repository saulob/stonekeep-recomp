#!/usr/bin/env bash
# What tools/test.sh needs beyond ci-deps.sh on the same Ubuntu 20.04 system, all under /opt/stonekeep-test: Node.js 22
# for the Worker, capstone and unicorn in a venv, and Lavapipe for the renderer tests. 20.04's Mesa has no
# VK_EXT_headless_surface, which SDL needs for a GPU device without a window, so Lavapipe alone is built from a pinned
# release, with the newer libdrm it asks for; the system libraries are left alone. Mesa offers that surface only with a
# window system compiled in (X11 here); no server is used. Run as root. UbuntuBuild runs it when asked
# (ubuntu-build provision-focal.sh --test-deps stonekeep).
#
#   packaging/linux/test-deps.sh
set -euo pipefail

NODE_VERSION=22.23.5
NODE_SHA256=cdeb8670a0c81f51b4dc4ac61919f9b1ad917b304bf8221eb939570663d240f8
MESA_VERSION=24.1.7
MESA_SHA256=ecd2e7b1c73998f4103542f39c6b8c968d251637ccc8caa42641aecb86cd2566
LIBDRM_VERSION=2.4.113
LIBDRM_SHA256=7fd7eb2967f63beb4606f22d50e277d993480d05ef75dd88a9bd8e677323e5e1
MESON_VERSION=1.3.2
MESON_SHA256=492eb450c8b073024276f916f5adbb3c4bb7e90e9e6ec124efda064f3d9b5baa
UNICORN_VERSION=2.1.4
PILLOW_VERSION=10.4.0
prefix=/opt/stonekeep-test

die() { echo "ERROR: $*" >&2; exit 1; }
step() { printf '\n==> %s\n' "$*"; }
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
[[ $(id -u) == 0 ]] || die 'run as root'
. /etc/os-release
[[ $ID == ubuntu && $VERSION_ID == 20.04 ]] || die "this is $PRETTY_NAME, not Ubuntu 20.04"
command -v clang >/dev/null || die 'run packaging/linux/ci-deps.sh first'
export DEBIAN_FRONTEND=noninteractive
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fetch() { # url sha256 file
    curl -fsSL --retry 3 --max-time 600 -o "$3" "$1"
    echo "$2  $3" | sha256sum -c --status - || die "$1 does not match its pinned SHA-256"
}

step 'Packages of the Ubuntu 20.04 archive'
apt-get update -qq
apt-get install -y -qq --no-install-recommends python3-venv python3-pip python3-mako llvm-12-dev bison flex \
    pkg-config ninja-build zlib1g-dev libexpat1-dev libx11-dev libx11-xcb-dev libxext-dev libxcb-randr0-dev \
    libxcb-dri2-0-dev libxcb-dri3-dev libxcb-present-dev libxcb-sync-dev libxcb-shm0-dev libxcb-xfixes0-dev \
    libxshmfence-dev >/dev/null

step "Node.js $NODE_VERSION"
if [[ $("$prefix/node/bin/node" --version 2>/dev/null) != "v$NODE_VERSION" ]]; then
    fetch "https://nodejs.org/dist/v$NODE_VERSION/node-v$NODE_VERSION-linux-x64.tar.xz" "$NODE_SHA256" "$work/node.tar.xz"
    mkdir -p "$prefix/node"
    tar -xJf "$work/node.tar.xz" -C "$prefix/node" --strip-components=1
fi
"$prefix/node/bin/node" --version

step 'Python research packages'
[[ -x $prefix/venv/bin/python ]] || python3 -m venv "$prefix/venv"
"$prefix/venv/bin/python" -m pip install --quiet --disable-pip-version-check -r "$root/tools/requirements.txt" \
    "unicorn==$UNICORN_VERSION" "pillow==$PILLOW_VERSION"
"$prefix/venv/bin/python" -I -B -c 'import capstone, unicorn, PIL; print("capstone", capstone.__version__, "unicorn", unicorn.__version__, "pillow", PIL.__version__)'

step "Lavapipe from Mesa $MESA_VERSION"
icd=$prefix/mesa/share/vulkan/icd.d/lvp_icd.x86_64.json
if [[ $(cat "$prefix/mesa/VERSION" 2>/dev/null) != "$MESA_VERSION x11" || ! -f $icd ]]; then
    fetch "https://archive.mesa3d.org/mesa-$MESA_VERSION.tar.xz" "$MESA_SHA256" "$work/mesa.tar.xz"
    fetch "https://github.com/mesonbuild/meson/releases/download/$MESON_VERSION/meson-$MESON_VERSION.tar.gz" \
        "$MESON_SHA256" "$work/meson.tar.gz"
    fetch "https://dri.freedesktop.org/libdrm/libdrm-$LIBDRM_VERSION.tar.xz" "$LIBDRM_SHA256" "$work/libdrm.tar.xz"
    tar -xJf "$work/mesa.tar.xz" -C "$work"
    tar -xJf "$work/libdrm.tar.xz" -C "$work"
    tar -xzf "$work/meson.tar.gz" -C "$work"
    meson() { python3 "$work/meson-$MESON_VERSION/meson.py" "$@"; }
    CC=clang meson setup "$work/libdrm-build" "$work/libdrm-$LIBDRM_VERSION" --prefix="$prefix/libdrm" --libdir=lib \
        --buildtype=release -Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled -Dvmwgfx=disabled \
        -Dcairo-tests=disabled -Dman-pages=disabled -Dvalgrind=disabled -Dtests=false
    ninja -C "$work/libdrm-build" -j4 install >/dev/null
    printf "[binaries]\nllvm-config = '/usr/bin/llvm-config-12'\n" > "$work/llvm.ini"
    PKG_CONFIG_PATH=$prefix/libdrm/lib/pkgconfig LDFLAGS="-Wl,-rpath,$prefix/libdrm/lib" CC=clang CXX=clang++ \
        meson setup "$work/build" "$work/mesa-$MESA_VERSION" \
        --native-file "$work/llvm.ini" --prefix="$prefix/mesa" --libdir=lib --buildtype=release \
        -Dplatforms=x11 -Dgallium-drivers=swrast -Dvulkan-drivers=swrast -Dllvm=enabled -Dshared-llvm=enabled \
        -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dgbm=disabled -Dglx=disabled \
        -Dvalgrind=disabled -Dlibunwind=disabled -Dzstd=disabled -Dxmlconfig=disabled -Dlmsensors=disabled
    ninja -C "$work/build" -j4
    ninja -C "$work/build" install >/dev/null
    echo "$MESA_VERSION x11" > "$prefix/mesa/VERSION"
fi
[[ -f $icd ]] || die "Lavapipe was not installed: $icd"

printf '\nReady: %s. tools/test.sh uses it from there.\n' "$prefix"
