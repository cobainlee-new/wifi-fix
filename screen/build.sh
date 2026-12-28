#!/bin/bash
# Builds abwifi (the App's screen) inside ghcr.io/autobleem2/autobleem-build:
#   docker run --rm -v "<mods/wifi-fix>:/work" ghcr.io/autobleem2/autobleem-build:latest bash /work/screen/build.sh [host|psc]
# app/wifi-fix/bin/abwifi  the console's (PSC toolchain, its SDL2 2.0.18 - the launcher's, in /tmp/lib at run time)
# out/abwifi-host          the same program for this machine, only to try it (AB_WIFI_TEST, see abwifi.c)
set -euo pipefail
cd /work/screen
mkdir -p /work/out /work/app/wifi-fix/bin
if [ "${1:-psc}" = psc ]; then
	P=/opt/psc/bin/armv8-sony-linux-gnueabihf; OUT=/work/app/wifi-fix/bin/abwifi
	$P-gcc --sysroot=/opt/psc/sysroot -Os -Wall -Wno-unused-function -march=armv7-a -mfpu=neon -mfloat-abi=hard \
		-I/opt/psc/sdl2/include/SDL2 -D_REENTRANT abwifi.c -o $OUT -L/opt/psc/sdl2/lib -lSDL2 -lm
	$P-strip $OUT
	file $OUT
	$P-readelf -d $OUT | grep -E "NEEDED|RPATH|RUNPATH" || true
	echo "GLIBC needed: $($P-readelf -V $OUT | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"
fi
if [ "${1:-host}" = host ]; then
	gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-sign-compare ${SAN:-} $(sdl2-config --cflags) abwifi.c -o /work/out/abwifi-host $(sdl2-config --libs) -lm
	echo "host build ok"
fi
