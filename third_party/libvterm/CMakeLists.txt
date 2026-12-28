# The Console's terminal: libvterm with repairs (CHANGES.md), built into the PC app and the phone app.
add_library(vterm STATIC src/encoding.c src/keyboard.c src/mouse.c src/parser.c src/pen.c src/screen.c src/state.c src/unicode.c src/vterm.c)
target_include_directories(vterm PUBLIC include PRIVATE src)
set_target_properties(vterm PROPERTIES C_STANDARD 99 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)
target_compile_options(vterm PRIVATE -w)
