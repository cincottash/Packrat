# The window

[← Guide](README.md)

## Go to Anything

**Ctrl+K**, the magnifier at the top left, or **Go ▸ Go to Anything…** opens one box over the window. A few letters find:

- the pages and their tabs, and every command of the menus, with its shortcut. A command that can't be used now is grey and says
  why. One that asks something asks as it does from its menu;
- films and shows of Jellyfin (when signed in), staged files, torrents, YouTube channels;
- servers, containers, the folders you opened or pinned in **Files**;
- the settings, each with what it is set to, and the articles of the guide.

The beginnings of words are enough, in any order (`dead night`), or only their first letters (`ltc`: Lock The Cards). Accents
don't matter, and one typing mistake in a word doesn't either. `>` first finds commands only.

The arrow keys and Page Up / Page Down choose, **Enter** opens, **Ctrl+Enter** shows a film or a folder of the server in
**Files**, **Esc** closes the box and gives the keyboard back to where it was. With nothing typed, what you used last comes
first (the last 30 are remembered, in the settings file).

While you type in a terminal of the **Console**, Ctrl+K is the shell's, as in every terminal: there **Ctrl+Shift+K** opens the
box, or the Go menu.

## Cards

<img align="right" width="300" src="../.github/readme/card-drag.gif" alt="A card is dragged by its title: it follows the pointer, a dashed frame shows where it lands, the other cards make room, and it is dropped there, then dragged back to the top">

- **Hide** / **Show** folds a card.
- Drag a card by its top, where the pointer turns into a hand, to another place or into the other column.
- Drag a card's lower right corner to size it. Everything that can be sized shows a small mark there while the pointer is on
  it. In a page with two columns that is the card's height, and for a card at the left the width of its column too; a
  double-click on the mark brings the usual size back. A locked card has no mark.
- **Snap Cards to Each Other** (in the View menu, in a card's right-click menu and in Customize): a card that is sized or
  moved jumps to the edges and sizes of the cards near it, and a thin line shows what it lines up with. Holding Alt does
  the opposite for that moment.
- On the Overview, VPN, Media Inspection, Storage Analyzer and Task Scheduler pages the cards are on a grid, in any size, and
  **Customize** chooses which ones there are.
- The padlock locks one card in place; **Lock Cards** in the header (or the View menu) keeps them all in place; turned
  off, each card's own padlock counts again.
- **Reset Layout** beside it (also in the View menu) puts the cards of the page shown back as they were at first: their
  places and sizes, open and unlocked. **Undo** brings yours back.

<br clear="right">

## Messages that lead on

What didn't work is said in a red bubble at the bottom of the page. It goes away after about 10 seconds, or stays while the
pointer is on it. If something can be set or done about it, the whole bubble can be clicked, and a link in it says where it
leads: **Add Media Folder…** opens that server's settings at the list of its media folders, **Sign In to Jellyfin** the Jellyfin
page, **Choose Folder on This PC…** the settings. The same goes for every line on a page that names such a place: it is underlined
while the pointer is on it. A message with nothing to set stays plain text.

## Jobs

**Jobs** in the header (or Ctrl+J) has everything that runs, on whichever page, in one list: [Jobs and notifications](jobs.md).

## Panels and lists

- **Sidebar:** the panel button at the top left (or Ctrl+B) folds it away and brings it back. Its picture shows which:
  with a filled panel while the sidebar is there, with an arrow while it's folded away.
- **Panels:** drag the edge between the columns, or the sidebar's edge or corner; double-click it for the usual width.
- **Files page:** Places and the details can be at either side of the folder: drag them by the strip at their top, which
  shows when the pointer is over them. Their padlock, or Lock Cards, keeps them there.
- **Lists:** drag a column's edge to resize it, its heading to move it, click a heading to sort. Right-click a
  heading for **Reset Column Widths**.
- **Window size:** everything follows it. The page's main list gets the wide column, wherever its card is. In a narrow
  window the sidebar and the other column get narrower first; then the sidebar folds away automatically, and comes back when
  there's room.

## Keyboard shortcuts

Right-click a command in any menu to change its shortcut, or see them all in **Settings ▸ Keyboard Shortcuts**.

![The Keyboard Shortcuts page of the Settings window: every command, grouped like the menus, with its keys](../.github/readme/settings-shortcuts.png)

**F1** opens the app's own guide at the page you're on.

## The View menu

44 color themes (hover over one to preview it), **Window Opacity**, units for sizes and speeds, and
**Reset View Options…**, which asks first and keeps the theme.

The Dark Themes and Light Themes use colors from open-source editor color schemes: [credits](reference.md#theme-credits).
