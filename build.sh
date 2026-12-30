#!/bin/sh
# Cross-compile the three bridges for QNX 6.5 / ARMv7 (MIB2 Delphi).
#
# You need a sysroot taken from YOUR OWN unit (its /lib, including libc.so.3). That sysroot is
# VW/QNX material and is NOT shipped here — extract it from your own device.
#
#   SYSROOT=/path/to/your/qnx-armle-sysroot   ./build.sh
#
set -e
: "${SYSROOT:?set SYSROOT to a sysroot extracted from your own unit (must contain libc.so.3)}"
OUT=./out
mkdir -p "$OUT"

CFLAGS="--target=armv7a-unknown-linux-gnueabi -mfloat-abi=softfp -marm -mno-unaligned-access \
  -fPIC -O2 -ffreestanding -fno-stack-protector -fno-builtin -nostdinc \
  -isystem $(clang -print-resource-dir)/include"

LDFLAGS="-shared -L $SYSROOT -l:libc.so.3 --hash-style=sysv -z norelro -z max-page-size=4096 --no-rosegment"

build() { # <src> <out.so>
  clang $CFLAGS -c "$1" -o "$OUT/$1.o"
  ld.lld "$OUT/$1.o" $LDFLAGS -o "$OUT/$2"
  echo "built $OUT/$2"
}

build waa_aa7.c       waa_aa.so
build waa_ml2.c       waa_ml.so
build devctl_spp9.c   waa_devctl.so

echo "Done. Copy the three .so to the card's /waa/ as waa_aa7.so, waa_ml2.so, waa_devctl_spp9.so"
echo "(the installer expects those names)."
