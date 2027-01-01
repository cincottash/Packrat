# Development

[← Guide](README.md)

The app is C++20 with Qt 6 (6.5 or newer) and CMake.

[Windows](#windows) · [Linux](#linux) · [Android](#android) · [Releases](#releases) ·
[Changing the icon](#changing-the-icon) · [Code layout](#code-layout)

## Windows

With [MSYS2](https://www.msys2.org) (UCRT64):

```
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja ^
          mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-qt6-svg mingw-w64-ucrt-x86_64-libssh2 ^
          mingw-w64-ucrt-x86_64-libtorrent-rasterbar mingw-w64-ucrt-x86_64-boost
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

For the single self-contained exe, also install `mingw-w64-ucrt-x86_64-qt6-static` and configure with
`-DSTATIC_BUILD=ON -DCMAKE_PREFIX_PATH=/ucrt64/qt6-static`. libtorrent, libssh2 and OpenSSL are linked in as static
libraries.

## Linux

The AppImage is built on Ubuntu 22.04 with Qt 6.12, which needs CMake 3.25 or newer: Ubuntu 22.04's own is older,
`pip install cmake` gives a new one. The first script builds libssh2 and libtorrent, which Ubuntu only has in older
versions; the second builds the app and packs it as one file:

```
bash packaging/linux/build-deps.sh ~/deps
QT_ROOT_DIR=~/Qt/6.12.0/gcc_64 bash packaging/linux/build-appimage.sh ~/deps ~/packrat-build
```

## Android

The phone app is Qt Quick, built with Qt 6.10.3 for Android, JDK 17 and NDK 27.2.12479018, on Windows (in Git Bash) or
Linux. An older Qt won't do: Google Play asks for libraries that work with memory pages of 16 KB. The script builds libssh2
and fetches OpenSSL for Android:

```
ANDROID_NDK_ROOT=<ndk> bash packaging/android/build-deps.sh ~/android-deps arm64-v8a
~/Qt/6.10.3/android_arm64_v8a/bin/qt-cmake -S . -B build-android -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DQT_HOST_PATH=~/Qt/6.10.3/gcc_64 -DANDROID_SDK_ROOT=<sdk> -DANDROID_NDK_ROOT=<ndk> -DANDROID_DEPS_DIR=~/android-deps
cmake --build build-android --target apk
```

The APK it makes is unsigned; sign it with your own key (`zipalign`, then `apksigner`).

## Releases

`.github/workflows/build-apps.yml` builds all three versions on GitHub and lists the packages the Linux and Android builds
need. A pull request keeps its builds for 14 days under [Actions](https://github.com/cincottash/Packrat/actions); every
merge into `main` publishes the next version with the three files attached.

The phone app is signed with the key in the repository's secrets (`ANDROID_KEYSTORE_BASE64` and
`ANDROID_KEYSTORE_PASSWORD`): Android updates an installed app only from the same key. In a fork's pull request, which
can't read them, the APK gets a key made for that run. To publish releases from a fork, add a key of your own (alias
`ytarch`) and put its certificate's SHA-256 in the workflow.

## Changing the icon

`resources/icon.svg` is the icon from 32 px up, `resources/icon_small.svg` the same head without its finest lines, for up to
24 px. The Windows icon is made from both with the small tool `packaging/make_icon.cpp` (it needs Qt SVG):

```
make_icon resources/icon.svg resources/icon_small.svg packaging/icon.ico
```

Android's icon is drawn in `android/res/drawable` (`icon_foreground.xml`, and `icon_monochrome.xml` for themed icons).

## Code layout

| Folder | What's there |
|---|---|
| `src/core` | No window code: channels and videos (`Library`), naming (`Naming`), `.nfo` files (`Nfo`), the yt-dlp engine and download queue, release names and IMDb matching (`ReleaseName`, `Imdb`, `Staging`), SSH and SFTP (`Ssh`), rsync (`Rsync`), service answers (`Services`). |
| `src/app` | The window and its pages, cards (`Cards`, `CardMover`), lists (`ListTable`), menus and shortcuts (`Shortcuts`), settings, themes, the built-in torrent engine (`BuiltinTorrents`), the terminal (`TerminalWidget`). |
| `src/mobile` | The phone app: its screens (`qml`) and what's behind them. `src/core`, the themes and the terminal are shared with the PC app. |
| `android` | The phone app's Android side: manifest, icons and the Java parts (key storage, unlocking, files, Tailscale, the code scanner). |
| `resources` | The icon, small pictures the themes use, and the editor and console font. |
| `packaging` | The Windows icon and version info (`app.rc.in`), the icon tool, the Linux desktop entry and AppImage scripts, the Android app's libraries. |
| `third_party/libvterm` | The Console's terminal: libvterm 0.3.3 with repairs, listed in its `CHANGES.md`. |
| `third_party/mpv` | The headers of mpv's library. The library itself is loaded when a film is played (`VideoEngine`, `PlayerLibrary`). |
