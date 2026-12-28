# libvterm 0.3.3 with repairs

This folder holds the sources of [libvterm](https://www.leonerd.org.uk/code/libvterm/) 0.3.3 by Paul Evans (MIT license,
see `LICENSE`), without its tests and tools. Packrat builds them into the app. What's different from the original:

- **Smaller window, scrolling region outside it** (`on_resize`): the region is given up. The next line feed crashed.
- **Saved cursor** (`savecursor`, `on_resize`): stays with its line and inside the screen when the size changes, and each
  screen has its own. Before, it came back where it was, also outside the screen, and the next change of the size ended the
  program. Bringing back a cursor that was never saved goes to the top left corner with the default colors, and leaving a
  full-screen program (`?1049l`) that wasn't there leaves it where it is.
- **Size changes while a full-screen program shows** (`resize_buffer`): the lines that go into the scrollback are the main
  screen's. They were the full-screen program's.
- **Lines that come back from the scrollback** (`resize_buffer`): with the new width, so a line that was wider before is
  whole again.
- **Repeat the last character** (`REP`): does nothing before the first character (it never ended), and stops before the
  right edge with a wide one (it crashed).
- **More than 16 numbers in a sequence, or numbers with very many digits** (`parser.c`): the rest is ignored. They were
  written past the array.
- **Combining characters after a change of the size** (`on_resize`): not added to a glyph that may be gone.

The reflow mode (`vterm_screen_enable_reflow`) isn't repaired: it still crashes on some input, and the app leaves it off.
