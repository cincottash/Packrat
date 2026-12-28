#!/usr/bin/env bash
# Prepares the libraries the Android app needs besides Qt, for one kind of phone, in the folder given:
#   OpenSSL   HTTPS and SSH's encryption (Android has none for apps): KDAB's ready-made builds, a pinned commit
#   libssh2   SSH and SFTP, built here as a static library
# The source archive is pinned to a version and checked against its SHA-256. Runs on Linux and in Git Bash.
#
#   ANDROID_NDK_ROOT=<ndk> bash packaging/android/build-deps.sh <folder> [arm64-v8a | x86_64]
set -euo pipefail

prefix=${1:?"Usage: build-deps.sh <folder to install into> [arm64-v8a | x86_64]"}
abi=${2:-arm64-v8a}
ndk=${ANDROID_NDK_ROOT:?"Set ANDROID_NDK_ROOT to the NDK's folder"}
api=28      # Android 9, the oldest the app runs on
case $abi in
    arm64-v8a | x86_64) ;;
    *) echo "Unknown kind of phone: $abi"; exit 2 ;;
esac

# In Git Bash CMake is a Windows program: it gets C:/... paths.
native() { if command -v cygpath > /dev/null; then cygpath -m "$1"; else printf '%s' "$1"; fi; }
mkdir -p "$prefix/$abi/lib" "$prefix/$abi/include"
prefix=$(native "$(cd "$prefix/$abi" && pwd)")
ndk=$(native "$ndk")
work=$(mktemp -d)
cd "$work"

fetch() {   # URL, SHA-256: downloads and unpacks into the current folder
    local file=${1##*/}
    curl -fsSL --retry 3 -o "$file" "$1"
    echo "$2  $file" | sha256sum --check --quiet
    tar -xzf "$file"
}

echo "== OpenSSL ($abi)"
git clone --quiet --filter=blob:none --no-checkout https://github.com/KDAB/android_openssl.git
# (No leading "/" in the patterns: Git Bash would turn them into Windows paths.)
git -C android_openssl sparse-checkout set --no-cone "ssl_3/include/" "ssl_3/$abi/*.so"
git -C android_openssl checkout --quiet b71f1470962019bd89534a2919f5925f93bc5779
cp android_openssl/ssl_3/$abi/libcrypto_3.so android_openssl/ssl_3/$abi/libssl_3.so "$prefix/lib/"
cp -r android_openssl/ssl_3/include/. "$prefix/include/"

fetch https://github.com/libssh2/libssh2/releases/download/libssh2-1.11.1/libssh2-1.11.1.tar.gz \
      d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7

echo "== libssh2 ($abi)"
cmake -S libssh2-1.11.1 -B b-ssh2 -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=$abi -DANDROID_PLATFORM=$api \
      -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCRYPTO_BACKEND=OpenSSL -DENABLE_ZLIB_COMPRESSION=OFF \
      -DOPENSSL_INCLUDE_DIR="$prefix/include" -DOPENSSL_CRYPTO_LIBRARY="$prefix/lib/libcrypto_3.so" \
      -DOPENSSL_SSL_LIBRARY="$prefix/lib/libssl_3.so" \
      -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF > ssh2.log 2>&1 || { tail -40 ssh2.log; exit 1; }
cmake --build b-ssh2 > ssh2-build.log 2>&1 || { tail -40 ssh2-build.log; exit 1; }
cmake --install b-ssh2 > /dev/null

ls -l "$prefix/lib"
