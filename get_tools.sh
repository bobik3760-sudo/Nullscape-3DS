#!/bin/bash
# Downloads makerom and bannertool into ./tools (tries several sources for bannertool).
mkdir -p tools/bannertool_dir/linux-x86_64 && cd tools || exit 1

curl -fL -o makerom.zip https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.17/makerom-v0.17-ubuntu_x86_64.zip || exit 1
unzip -o makerom.zip -d makerom_dir || exit 1

B=bannertool_dir/linux-x86_64/bannertool
ok=0

echo "== bannertool: try release 1.2.0"
if curl -fL -o bannertool.zip https://github.com/Steveice10/bannertool/releases/download/1.2.0/bannertool.zip && unzip -o bannertool.zip -d bannertool_dir; then ok=1; fi

if [ "$ok" != 1 ]; then
  echo "== bannertool: try pinned buildtools binary"
  if curl -fL -o "$B" https://raw.githubusercontent.com/Steveice10/buildtools/1ea00aaa369d80a825002e5d514dddff2305f88b/3ds/bannertool-linux64; then ok=1; fi
fi

if [ "$ok" != 1 ]; then
  echo "== bannertool: build from source mirror"
  if git clone --recursive https://github.com/RedTopper/bannertool src_bt && (cd src_bt && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j2); then
    f=$(find src_bt -type f -name bannertool -perm -u+x | head -1)
    if [ -n "$f" ]; then cp "$f" "$B"; ok=1; fi
  fi
fi

[ "$ok" = 1 ] || { echo "Could not obtain bannertool"; exit 1; }
find . -maxdepth 3 -type f | head -30
