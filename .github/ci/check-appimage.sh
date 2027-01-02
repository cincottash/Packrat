#!/usr/bin/env bash
# Checks a finished AppImage: every part is there, it draws its window, starts and keeps running, and copes with
# Wayland desktops and with no display at all. Needs xvfb.
#
#   bash .github/ci/check-appimage.sh Packrat-x86_64.AppImage [folder for the pictures]
set -euo pipefail

app=$(realpath "$1")
tmp=$(mktemp -d)
pictures=${2:-$tmp}
mkdir -p "$pictures" "$tmp/home"
pictures=$(realpath "$pictures")
export HOME=$tmp/home XDG_CONFIG_HOME=$tmp/home/.config      # nothing of the real home folder is read or written
unset QT_ROOT_DIR QT_PLUGIN_PATH QML2_IMPORT_PATH LD_LIBRARY_PATH   # the AppImage's own Qt, not the build's
cd "$tmp"

echo "== every part is there"
APPIMAGE_EXTRACT_AND_RUN=1 QT_QPA_PLATFORM=offscreen "$app" --self-check

"$app" --appimage-extract > /dev/null
run=$tmp/squashfs-root/AppRun
if ldd "$tmp/squashfs-root/usr/bin/Packrat" | grep "not found"; then echo "Libraries are missing"; exit 1; fi

echo "== it needs no library that a standard desktop may lack"   # (Ubuntu 26.04 has no libOpenGL.so.0 until some program installs it)
for lib in libOpenGL.so.0 libGLX.so.0; do
    [ -e "$tmp/squashfs-root/usr/lib/$lib" ] && continue
    users=$(find "$tmp/squashfs-root/usr" -type f \( -name '*.so*' -o -perm -u+x \) \
            -exec sh -c 'readelf -d "$1" 2> /dev/null | grep -q "NEEDED.*\[$2\]" && echo "$1"' _ {} "$lib" \;)
    if [ -n "$users" ]; then echo "$lib is needed by:"; echo "$users"; exit 1; fi
done

echo "== it draws its window"
QT_QPA_PLATFORM=offscreen "$run" --sample --screenshot "$pictures/linux.png"
test -s "$pictures/linux.png"

echo "== it starts and keeps running"
QT_QPA_PLATFORM=offscreen "$run" --data-folder "$tmp/data" &
pid=$!
sleep 10
if ! kill -0 "$pid" 2> /dev/null; then
    code=0; wait "$pid" || code=$?
    echo "It exited early (code $code)"; exit 1
fi
kill "$pid"
wait "$pid" 2> /dev/null || true

echo "== a desktop that tells Qt programs to use Wayland: through XWayland"
for platform in wayland "wayland;xcb"; do
    rm -f "$tmp/wayland.png"
    xvfb-run -a env QT_QPA_PLATFORM="$platform" XDG_SESSION_TYPE=wayland WAYLAND_DISPLAY=wayland-0 \
        "$run" --sample --screenshot "$tmp/wayland.png"
    test -s "$tmp/wayland.png"
done

echo "== no display: a plain message, not a crash"
code=0
said=$(env -u DISPLAY QT_QPA_PLATFORM=wayland "$run" --sample --screenshot "$tmp/none.png" 2>&1) || code=$?
echo "$said"
[ "$code" -eq 1 ]
grep -q "needs an X11 display" <<< "$said"
echo "== all fine"
