#!/usr/bin/env bash
# Builds the app and packs it as one file that runs on any recent 64-bit Linux: Packrat-x86_64.AppImage.
# Build it on the oldest Ubuntu it should run on (the releases use 22.04).
#
#   bash packaging/linux/build-deps.sh "$HOME/deps"                      (once)
#   QT_ROOT_DIR=<Qt>/6.12.0/gcc_64 bash packaging/linux/build-appimage.sh "$HOME/deps" <output folder> [version]
set -euo pipefail

usage="Usage: build-appimage.sh <folder of build-deps.sh> <output folder> [version]"
repo=$(cd "$(dirname "$0")/../.." && pwd)
deps=$(cd "${1:?$usage}" && pwd)
mkdir -p "${2:?$usage}"
out=$(cd "$2" && pwd)
version=${3:-}
qt=${QT_ROOT_DIR:?"Set QT_ROOT_DIR to Qt's folder, such as ~/Qt/6.12.0/gcc_64"}

echo "== build"
cmake -S "$repo" -B "$out/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps;$qt" -DRELEASE_VERSION="$version"
cmake --build "$out/build"

echo "== package"
cd "$out"
for tool in linuxdeploy/linuxdeploy linuxdeploy-plugin-qt/linuxdeploy-plugin-qt; do
    name=${tool#*/}
    [ -x "$name" ] || curl -fsSL --retry 3 -o "$name" "https://github.com/linuxdeploy/${tool%/*}/releases/download/continuous/$name-x86_64.AppImage"
    chmod +x "$name"
done
# The app uses only the SQLite driver. linuxdeploy would bundle every SQL driver of Qt and stops at one whose library
# isn't installed (Mimer, Oracle): the others are put aside while it runs.
drivers=$qt/plugins/sqldrivers
aside=$qt/plugins/sqldrivers-aside
back() { if [ -d "$aside" ]; then find "$aside" -type f -exec mv -t "$drivers" {} +; rmdir "$aside"; fi; }
trap back EXIT
mkdir -p "$aside"
find "$drivers" -type f ! -name libqsqlite.so -exec mv -t "$aside" {} +

rm -rf AppDir
cp "$repo/resources/icon.svg" Packrat.svg
export APPIMAGE_EXTRACT_AND_RUN=1            # build servers and containers have no FUSE: AppImages unpack themselves
export QMAKE=$qt/bin/qmake
export LD_LIBRARY_PATH=$qt/lib
export EXTRA_PLATFORM_PLUGINS=libqoffscreen.so EXTRA_QT_MODULES=svg
export LDAI_OUTPUT=Packrat-x86_64.AppImage OUTPUT=Packrat-x86_64.AppImage
./linuxdeploy --appdir AppDir --executable build/Packrat --desktop-file "$repo/packaging/linux/Packrat.desktop" \
    --icon-file Packrat.svg --plugin qt --output appimage
ls -l Packrat-x86_64.AppImage
