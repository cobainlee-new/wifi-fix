#!/usr/bin/env bash
# Builds app/wifi-fix/files/8188eu.ko, Realtek's RTL8188EU driver 5.13.3, for the console's kernel (4.4.22). In the image
# AutoBleem is built in, from the folder of this repository:
#   docker run --rm -v "$PWD:/work" ghcr.io/autobleem2/autobleem-build:latest bash /work/driver/build.sh
# The result is out/8188eu.ko. It takes the exact revisions the published file was made from. The code is the same; the
# checksum is not, because the folder it was built in and the date and time are part of the file.
set -euo pipefail
DRIVER=163badb4564be50ce11aa3e6fdd2e18f3e4c4b90		# github.com/ivanovborislav/rtl8188eu
KERNEL=63554ef7af80ebb00ff6e80fad84c67e74ed5b01		# github.com/autobleem2/psc-kernel
CONFIG=22095742248385a4a8d2ced3c79ccd5c3c18afa7		# github.com/autobleem2/psc-kernel-payload
CROSS=/opt/psc/bin/armv8-sony-linux-gnueabihf-
K=${BUILD_DIR:-/tmp/build}; J=${JOBS:-$(nproc)}
fetch() {	# FOLDER REPOSITORY REVISION
	[ -d "$1/.git" ] && return
	git init -q "$1"
	git -C "$1" fetch -q --depth 1 "https://github.com/$2.git" "$3"
	git -C "$1" checkout -q FETCH_HEAD
}
mkdir -p "$K/kernel-build" "$K/bin" /work/out
fetch "$K/kernel" autobleem2/psc-kernel $KERNEL
fetch "$K/payload" autobleem2/psc-kernel-payload $CONFIG
fetch "$K/driver" ivanovborislav/rtl8188eu $DRIVER
install -m755 /work/driver/bc.py "$K/bin/bc"
export PATH="$K/bin:$PATH"

# the kernel, only as far as a module needs it
P=$K/payload/board/psc
cat "$P/linux_autobleem_config" "$P/linux-common.fragment" > "$K/kernel-build/.config"
cp -r "$K/kernel/initramfs" "$K/kernel-build/" 2>/dev/null || true
M() { make -C "$K/kernel" O="$K/kernel-build" ARCH=arm CROSS_COMPILE=$CROSS LOCALVERSION= "$@"; }
M olddefconfig > "$K/kernel.log" 2>&1
M -j"$J" modules_prepare >> "$K/kernel.log" 2>&1

cd "$K/driver"
git checkout -q -- . && patch -p1 < /work/driver/rtl8188eu-console.patch
make -j"$J" ARCH=arm CROSS_COMPILE=$CROSS KSRC="$K/kernel-build" KVER=4.4.22 modules > "$K/driver.log" 2>&1 || { tail -30 "$K/driver.log"; exit 1; }
${CROSS}strip --strip-debug -o /work/out/8188eu.ko 8188eu.ko
sha256sum /work/out/8188eu.ko
