#!/usr/bin/env bash
# Builds the tiler (Release) on Linux with the libraries of the distribution (Ubuntu 24.04 or newer).
# Usage: ./build.sh [deps] [test]
#   deps  installs the packages (with sudo) and downloads the two libraries that Ubuntu does not have, at fixed versions
#   test  runs the tests after the build
set -euo pipefail
cd "$(dirname "$0")"
prefix=$PWD/build/deps

KTX=4.4.2
KTX_SHA=a8781bad05f9624edbf910b7f258cd0a4ba7d3e63b49ecc0a0ab440bf6a0a245
EARCUT=v2.2.4
EARCUT_SHA=3b838bc3f643d34ced850b6d53b19e2d9abdf6c2c067425b02868d131379b3cc

if [[ " $* " == *" deps "* ]]; then
  sudo=$([[ $EUID == 0 ]] || echo sudo)
  $sudo apt-get update -qq
  $sudo apt-get install -y -qq g++-13 ninja-build cmake ccache libgdal-dev nlohmann-json3-dev libcli11-dev libgtest-dev libmeshoptimizer-dev
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT
  curl -sSLf --retry 3 -o "$tmp/ktx.tar.bz2" "https://github.com/KhronosGroup/KTX-Software/releases/download/v$KTX/KTX-Software-$KTX-Linux-x86_64.tar.bz2"
  curl -sSLf --retry 3 -o "$tmp/earcut.hpp" "https://raw.githubusercontent.com/mapbox/earcut.hpp/$EARCUT/include/mapbox/earcut.hpp"
  echo "$KTX_SHA  $tmp/ktx.tar.bz2
$EARCUT_SHA  $tmp/earcut.hpp" | sha256sum --check --quiet
  mkdir -p "$prefix/include/mapbox"
  tar xjf "$tmp/ktx.tar.bz2" -C "$prefix" --strip-components=1
  cp "$tmp/earcut.hpp" "$prefix/include/mapbox/"
  # the archive leaves out the file that tells CMake where the library is
  cat > "$prefix/lib/cmake/ktx/KtxTargets-release.cmake" <<'CMAKE'
set_property(TARGET KTX::ktx APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
set_target_properties(KTX::ktx PROPERTIES IMPORTED_LOCATION_RELEASE "${_IMPORT_PREFIX}/lib/libktx.so.4" IMPORTED_SONAME_RELEASE "libktx.so.4")
CMAKE
fi

launcher=$(command -v ccache || true)
cmake --preset linux -DCMAKE_CXX_COMPILER="${CXX:-g++-13}" -DCMAKE_PREFIX_PATH="$prefix" ${launcher:+-DCMAKE_CXX_COMPILER_LAUNCHER="$launcher"}
cmake --build --preset linux
if [[ " $* " == *" test "* ]]; then ctest --preset linux; fi
echo "built: $PWD/build/linux/tiler"
