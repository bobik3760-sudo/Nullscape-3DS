#!/bin/bash
# Runs inside the devkitpro/devkitarm container.
need=0
[ -f /opt/devkitpro/libctru/include/citro2d.h ] || need=1
[ -x /opt/devkitpro/tools/bin/3dsxtool ] || need=1
[ -x /opt/devkitpro/tools/bin/picasso ] || need=1
if [ "$need" = 1 ]; then
  ok=0
  for i in 1 2 3 4 5 6; do
    echo "Installing 3ds-dev (attempt $i)"
    if dkp-pacman -Syu --noconfirm 3ds-dev; then ok=1; break; fi
    sleep 30
  done
  if [ "$ok" != 1 ]; then echo "Could not reach pkg.devkitpro.org"; exit 1; fi
fi
make
