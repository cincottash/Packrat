title: Use the Console
info: Commands on your server
intro: Type commands on your server, from here.
minutes: 2
for: pc, phone

## Open It
pc: Choose the server and click **Open Session**. Each session is a tab. On the Files page, **Open Console Here** starts in the folder you see.
phone: Tap **Console**. The session stays while you use other screens. In Files, the menu's **Console in This Folder** starts there.
open: console
## Copy and Paste
pc: Ctrl+Shift+C and Ctrl+Shift+V. Ctrl+C alone stops a running command, as in every terminal.
pc: Ctrl+K belongs to the terminal too while you type in it. Ctrl+Shift+K opens **Go to Anything** there, as does the **Go** menu.
phone: Hold your finger on the text to select it. **Paste** is in the menu. The row above the keyboard has Esc, Tab, Ctrl and the arrows.
## pc: Find Something, Larger Text
**Search This Session** at the top finds what has already gone by: Enter goes further up, Shift+Enter further down. Ctrl and the mouse wheel makes the text larger or smaller, Ctrl+0 as it was.
## Useful Commands
How full the drives are:
command: df -h
What uses the most memory (Q ends it):
command: top
Bring the system up to date (Ubuntu and Debian):
command: sudo apt update && sudo apt upgrade
Start the server again:
command: sudo reboot
## pc: Keep Commands You Use Often
**Saved Commands** beside the session has some to start with, and yours: **New…** at the bottom, or **Edit…** in the menu of the right mouse button. A click on a command's arrow runs it. Drag commands to sort them, and into folders.
A command with a shield changes something. It is only typed into the session: read it there, then press Enter to run it.
## pc: Ask for a Value First
Put a name in braces and Packrat asks for it before the command runs. For Container, Drive, Service and Folder it offers what the server has:
command: docker restart {Container}
## pc: Let the Server Run It Automatically
**On a Schedule…** in a command's menu, for example every Sunday at 4:00. The server does it, also while this PC is off. Packrat shows the lines it adds to your crontab there before it writes them, and never touches the others.
A clock marks these commands: a red one means that the last run ended with an error, or that the lines are no longer there. **Show Output…** shows what it said. While another page is open, a failed run comes into the list of jobs, and Packrat tells you.
## phone: Keep Commands You Use Often
**Saved Commands** in the menu types them in for you. They run when you tap Enter.
## A Command That Won't End
Ctrl+C stops it. When a session has ended, Enter connects it again. If a page of text stays on the screen, Q closes it.

## Next Steps
- docker
- password-blank
