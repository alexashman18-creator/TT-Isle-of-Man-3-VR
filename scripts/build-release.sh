#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds TT3VR.asi, the launcher, the NSIS installer and the portable zip.
# Usage: scripts/build-release.sh [version]      (default 0.4.0)
# Needs: cmake, ninja, mingw-w64, makensis, zip, python3, curl.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION="${1:-${TT3VR_VERSION:-0.4.0}}"
REL=artifacts/release
STAGE="$REL/stage/TT3VR-v${VERSION}-portable"

echo "== TT3VR.asi"
cmake -S . -B artifacts/build-asi -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build artifacts/build-asi --target TT3VR >/dev/null

echo "== launcher"
mkdir -p artifacts/launcher
x86_64-w64-mingw32-windres -I launcher launcher/launcher.rc -O coff -o artifacts/launcher/launcher_res.o
x86_64-w64-mingw32-g++ -std=c++17 -O2 -Wall -municode -mwindows -static -static-libgcc -static-libstdc++ \
  launcher/launcher.cpp artifacts/launcher/launcher_res.o -o artifacts/launcher/TT3VR-Launcher.exe \
  -lcomctl32 -lshell32 -lole32 -luuid -lgdi32 -ladvapi32

echo "== redistributables"
scripts/fetch-redist.sh

echo "== stage"
rm -rf "$REL/stage" && mkdir -p "$STAGE/payload" "$STAGE/licenses"
cp artifacts/TT3VR.asi artifacts/redist/version.dll artifacts/redist/openxr_loader.dll "$STAGE/payload/"
python3 scripts/extract-default-ini.py "$STAGE/payload/TT3VR.ini"
cp artifacts/launcher/TT3VR-Launcher.exe "$STAGE/"
cp README.md CHANGELOG.md LICENSE THIRD-PARTY-NOTICES.md "$STAGE/"
cp artifacts/redist/licenses/*.txt "$STAGE/licenses/"
sed "s/@VERSION@/${VERSION}/g" docs/INSTALL-PORTABLE.txt > "$STAGE/INSTALL.txt"

echo "== zip"
(cd "$REL/stage" && rm -f "../TT3VR-v${VERSION}-portable.zip" && zip -qr "../TT3VR-v${VERSION}-portable.zip" "TT3VR-v${VERSION}-portable")

echo "== installer"
makensis -V2 "-DVERSION=${VERSION}" "-DSTAGE=$PWD/$STAGE" "-DOUTFILE=$PWD/$REL/TT3VR-Setup.exe" installer/tt3vr.nsi

(cd "$REL" && sha256sum "TT3VR-Setup.exe" "TT3VR-v${VERSION}-portable.zip" > SHA256SUMS.txt)
ls -la "$REL"
cat "$REL/SHA256SUMS.txt"
