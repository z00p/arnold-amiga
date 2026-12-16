#!/bin/bash
# Auto-start disks (2.3), headless (WSL root):
#   MSYS_NO_PATHCONV=1 wsl -d Debian -u root -- bash <repo>/build/next23/tools/autodisk_test.sh < /dev/null
# Each disk on HW=6128 and PLUS (system.cpr) with AUTODISK=1, picture at frame F (default 1500).
# Without AUTODISK the same run stops at BASIC (the "off" pictures). Output: run/autodisk/.
D=${D:-/opt/src/n23ad-hd}; F=${F:-1500}
OUT=$(cd "$(dirname "$0")/.." && pwd)/build/next23/run/autodisk; mkdir -p $OUT
DISKS=${DISKS:-$(cd "$(dirname "$0")/.." && pwd)/run/disks-local}
cd $D/src
for dsk in "$DISKS"/*.dsk; do
  b=$(basename "$dsk" .dsk | tr ' ()[]' '_____')
  for HWM in 6128 PLUS; do
    c=x; [ $HWM = PLUS ] && c=$D/roms/cpcplus/system.cpr
    for AD in 1 0; do
      k=/tmp/ad.keys; echo "$F QUIT" > $k
      r=$(HW=$HWM ROMDIR=$D/roms DISKA="$dsk" AUTODISK=$AD ../hd 99999999 $OUT/$b-$HWM-ad$AD.ppm $c 8 $k 2>&1 | grep -E "^disk: (auto|no auto)")
      echo "$b $HWM AUTODISK=$AD: ${r:-(none)}"
    done
  done
done
