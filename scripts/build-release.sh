#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds TT3VR.asi, the launcher, the NSIS installer and the portable zip.
# Usage: scripts/build-release.sh [version]      (default 0.4.4)
# Needs: cmake, ninja, mingw-w64, makensis, zip, python3, curl.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION="${1:-${TT3VR_VERSION:-0.4.4}}"
REL=artifacts/release
STAGE="$REL/stage/TT3VR-v${VERSION}-portable"

echo "== TT3VR.asi (fresh rebuild)"
cmake -S . -B artifacts/build-asi -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build artifacts/build-asi --target TT3VR >/dev/null
cp -f artifacts/build-asi/TT3VR.asi artifacts/TT3VR.asi
FRESH_ASI_SHA="$(sha256sum artifacts/build-asi/TT3VR.asi | awk '{print $1}')"
echo "   TT3VR.asi SHA256: $FRESH_ASI_SHA"

echo "== launcher (fresh rebuild)"
mkdir -p artifacts/launcher
rm -f artifacts/launcher/TT3VR-Launcher.exe artifacts/launcher/launcher_res.o
x86_64-w64-mingw32-windres -I launcher launcher/launcher.rc -O coff -o artifacts/launcher/launcher_res.o
x86_64-w64-mingw32-g++ -std=c++17 -O2 -Wall -municode -mwindows -static -static-libgcc -static-libstdc++ \
  launcher/launcher.cpp artifacts/launcher/launcher_res.o -o artifacts/launcher/TT3VR-Launcher.exe \
  -lcomctl32 -lshell32 -lole32 -luuid -lgdi32 -ladvapi32
FRESH_LAUNCHER_SHA="$(sha256sum artifacts/launcher/TT3VR-Launcher.exe | awk '{print $1}')"
echo "   TT3VR-Launcher.exe SHA256: $FRESH_LAUNCHER_SHA"

echo "== redistributables"
scripts/fetch-redist.sh

echo "== stage"
rm -rf "$REL/stage" && mkdir -p "$STAGE/payload" "$STAGE/licenses"
cp -f artifacts/TT3VR.asi artifacts/redist/version.dll artifacts/redist/openxr_loader.dll "$STAGE/payload/"
python3 scripts/extract-default-ini.py "$STAGE/payload/TT3VR.ini"
cp -f artifacts/launcher/TT3VR-Launcher.exe "$STAGE/"
cp -f README.md CHANGELOG.md LICENSE THIRD-PARTY-NOTICES.md "$STAGE/"
cp -f artifacts/redist/licenses/*.txt "$STAGE/licenses/"
sed "s/@VERSION@/${VERSION}/g" docs/INSTALL-PORTABLE.txt > "$STAGE/INSTALL.txt"

STAGED_ASI_SHA="$(sha256sum "$STAGE/payload/TT3VR.asi" | awk '{print $1}')"
STAGED_LAUNCHER_SHA="$(sha256sum "$STAGE/TT3VR-Launcher.exe" | awk '{print $1}')"
if [ "$STAGED_ASI_SHA" != "$FRESH_ASI_SHA" ]; then
  echo "ERROR: Staged TT3VR.asi SHA ($STAGED_ASI_SHA) != fresh build SHA ($FRESH_ASI_SHA)" >&2
  exit 1
fi
if [ "$STAGED_LAUNCHER_SHA" != "$FRESH_LAUNCHER_SHA" ]; then
  echo "ERROR: Staged TT3VR-Launcher.exe SHA ($STAGED_LAUNCHER_SHA) != fresh build SHA ($FRESH_LAUNCHER_SHA)" >&2
  exit 1
fi

echo "== zip"
(cd "$REL/stage" && rm -f "../TT3VR-v${VERSION}-portable.zip" && zip -qr "../TT3VR-v${VERSION}-portable.zip" "TT3VR-v${VERSION}-portable")

echo "== installer"
makensis -V2 "-DVERSION=${VERSION}" "-DSTAGE=$PWD/$STAGE" "-DOUTFILE=$PWD/$REL/TT3VR-Setup.exe" installer/tt3vr.nsi

(cd "$REL" && sha256sum "TT3VR-Setup.exe" "TT3VR-v${VERSION}-portable.zip" > SHA256SUMS.txt)
ls -la "$REL"
cat "$REL/SHA256SUMS.txt"
