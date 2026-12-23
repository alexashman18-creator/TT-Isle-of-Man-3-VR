#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Fetches / builds the redistributable third-party DLLs that ship with TT3VR:
#   version.dll        Ultimate ASI Loader x64 (MIT) - official release dinput8.dll, renamed
#   openxr_loader.dll  Khronos OpenXR loader (Apache-2.0) - built from the OpenXR-SDK source
# Output: artifacts/redist/{version.dll,openxr_loader.dll,licenses/*.txt}
set -euo pipefail
cd "$(dirname "$0")/.."
UAL_VERSION="${UAL_VERSION:-v10.1.4}"
OXR_TAG="${OXR_TAG:-release-1.1.65}"
OUT=artifacts/redist
WORK=artifacts/redist-work
mkdir -p "$OUT/licenses" "$WORK"

if [ ! -f "$OUT/version.dll" ]; then
  echo "== Ultimate ASI Loader $UAL_VERSION"
  curl -fsSL -o "$WORK/ual.zip" "https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/${UAL_VERSION}/Ultimate-ASI-Loader-NoPDB_x64.zip"
  (cd "$WORK" && rm -f dinput8.dll && unzip -oq ual.zip dinput8.dll && cp dinput8.dll ../redist/version.dll)
  curl -fsSL -o "$OUT/licenses/Ultimate-ASI-Loader-LICENSE.txt" "https://raw.githubusercontent.com/ThirteenAG/Ultimate-ASI-Loader/${UAL_VERSION}/license"
fi

if [ ! -f "$OUT/openxr_loader.dll" ]; then
  echo "== Khronos OpenXR loader $OXR_TAG"
  if [ ! -d "$WORK/OpenXR-SDK" ]; then
    git clone --depth 1 -b "$OXR_TAG" https://github.com/KhronosGroup/OpenXR-SDK.git "$WORK/OpenXR-SDK"
  fi
  SDK="$WORK/OpenXR-SDK"
  # mingw-w64 headers lack WINAPI_PARTITION_SYSTEM; the SDK treats -Wundef as an error.
  sed -i 's/openxr_loader PRIVATE -Werror=undef)/openxr_loader PRIVATE -Werror=undef -Wno-error=undef)/' "$SDK/src/loader/CMakeLists.txt" || true
  cmake -S "$SDK" -B "$SDK/build-mingw" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain-mingw64.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DDYNAMIC_LOADER=ON -DBUILD_TESTS=OFF -DBUILD_API_LAYERS=OFF \
    -DCMAKE_SHARED_LINKER_FLAGS="-static -static-libgcc -static-libstdc++" >/dev/null
  cmake --build "$SDK/build-mingw" --target openxr_loader >/dev/null
  cp "$SDK/build-mingw/src/loader/libopenxr_loader.dll" "$OUT/openxr_loader.dll"
  cp "$SDK/LICENSES/Apache-2.0.txt" "$OUT/licenses/OpenXR-SDK-LICENSE-Apache-2.0.txt"
fi
cp extern/minhook/LICENSE.txt "$OUT/licenses/MinHook-LICENSE.txt"
ls -la "$OUT" "$OUT/licenses"
