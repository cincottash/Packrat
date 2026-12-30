// The app's base look under its style sheet (Themes.cpp): Fusion, with what a style sheet can't say.
// - No underlined shortcut letters; the number and date boxes have the other fields' left margin.
// - Message boxes: line icons, what it is about in larger letters, the button that goes on in the accent color, and the
//   safe one is what Enter presses where something would be lost for good.
// - A window that asks something grows with its text: nothing in it is squeezed or cut when a line is added.
// - The button that goes on is in the accent color in every window with OK and Cancel.
// - Menus have round corners, room around their icons, and stay inside the window; their buttons go dark again after.
// - A long tooltip is several short lines instead of one across the whole screen.
// - The mouse wheel over a drop-down scrolls the page instead of changing the value.
// - Keys are called what is written on them: Enter, Delete.
#pragma once

#include <QString>

class QFont;
class QStyle;

namespace basestyle {

void install();                                                  // once, right after the QApplication is made
// The text in lines of about `widest` pixels, cut between words (a long path: anywhere). Rich text stays as it is.
QString tipLines(const QString& text, int widest = 420);

}  // namespace basestyle
