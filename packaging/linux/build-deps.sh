#!/usr/bin/env bash
# Builds the libraries Ubuntu's own packages are too old for, as static libraries, into the folder given:
#   libssh2     SSH and SFTP (before 1.11, RSA keys are refused by today's servers)
#   libtorrent  the built-in torrent engine (the same version as in the Windows build)
# Each source archive is pinned to a version and checked against its SHA-256.
#
#   bash packaging/linux/build-deps.sh "$HOME/deps"
#   cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/deps;<Qt>"
set -euo pipefail

prefix=${1:?"Usage: build-deps.sh <folder to install into>"}
mkdir -p "$prefix/lib" "$prefix/include"
prefix=$(cd "$prefix" && pwd)
work=$(mktemp -d)
cd "$work"

fetch() {   # URL, SHA-256: downloads and unpacks into the current folder
    local file=${1##*/}
    curl -fsSL --retry 3 -o "$file" "$1"
    echo "$2  $file" | sha256sum --check --quiet
    tar -xzf "$file"
}

fetch https://github.com/libssh2/libssh2/releases/download/libssh2-1.11.1/libssh2-1.11.1.tar.gz \
      d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7
fetch https://github.com/arvidn/libtorrent/releases/download/v2.1.2/libtorrent-rasterbar-2.1.2.tar.gz \
      3362546d9cd71b9e49ee6cac7d3f1f914ce9cdb217c86b63d5b22cbed0334dbc

common=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib)

echo "== libssh2"
cmake -S libssh2-1.11.1 -B b-ssh2 "${common[@]}" -DCRYPTO_BACKEND=OpenSSL -DENABLE_ZLIB_COMPRESSION=OFF \
      -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF > ssh2.log
cmake --build b-ssh2 > ssh2-build.log || { tail -40 ssh2-build.log; exit 1; }
cmake --install b-ssh2 > /dev/null

echo "== libtorrent"
cmake -S libtorrent-rasterbar-2.1.2 -B b-lt "${common[@]}" -DCMAKE_CXX_STANDARD=20 -Dwebtorrent=OFF > lt.log \
    || { tail -40 lt.log; exit 1; }
cmake --build b-lt > lt-build.log || { tail -40 lt-build.log; exit 1; }
cmake --install b-lt > /dev/null

ls -l "$prefix/lib"
