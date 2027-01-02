# Packrat on Linux (experimental)

[← Guide](README.md)

The AppImage is built on Ubuntu 22.04 and tested on Ubuntu 24.04 with GNOME, Xfce and sway: every page, menus, settings,
dragging cards, the tray icon. On Ubuntu 26.04 it starts and passes its self-check. All of this ran in a virtual system, not on
a PC of its own, and without a media server behind it: please [report](https://github.com/cincottash/Packrat/issues) what doesn't work.

1. Download **[Packrat-x86_64.AppImage](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-x86_64.AppImage)**
   (an [AppImage](https://appimage.org): one file, nothing to install).
2. Make it executable (`chmod +x Packrat-x86_64.AppImage`) and run it.

On a Wayland desktop it runs through XWayland. Its letters are the desktop's own, and its windows for choosing files are
Packrat's.

GNOME's dock shows a gear instead of the icon until Packrat has an entry in the applications menu. A tool such as
[Gear Lever](https://github.com/mijorus/gearlever) makes one from the AppImage. On GNOME, **Keep Running Beside the Clock**
needs the AppIndicator extension, which Ubuntu brings along; without it, closing the window ends Packrat.

To play films in Packrat, install mpv's library: `libmpv2` on Debian and Ubuntu, `mpv-libs` on Fedora, `mpv` on Arch.

Passwords are kept differently than on Windows: [Passwords and keys](reference.md#passwords-and-keys).
