# Packrat on Linux (experimental)

[← Guide](README.md)

The AppImage is built on Ubuntu 22.04, starts there, draws its window, and every part answers its self-check. It hasn't
been used on a real Linux desktop yet: please [report](https://github.com/cincottash/Packrat/issues) what doesn't work.

1. Download **[Packrat-x86_64.AppImage](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-x86_64.AppImage)**
   (an [AppImage](https://appimage.org): one file, nothing to install).
2. Make it executable (`chmod +x Packrat-x86_64.AppImage`) and run it.

On a Wayland desktop it runs through XWayland.

To play films in Packrat, install mpv's library: `libmpv2` on Debian and Ubuntu, `mpv-libs` on Fedora, `mpv` on Arch.

Passwords are kept differently than on Windows: [Passwords and keys](reference.md#passwords-and-keys).
