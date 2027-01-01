// The file manager's work on the server, as shell commands run over SSH (one command for many files, done on the
// server itself: copying a folder never goes through this PC), and their output read back. No GUI, no network here,
// so every command can be tried with a local POSIX shell.
#pragma once

#include <QDateTime>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

namespace core { class SshSession; }

namespace core::remote {

// A command that ends when the SSH channel closes (Stop): it runs in the background while a reader waits on the
// channel's input, which ends when the app closes the channel, and then stops it. Its exit code is the command's.
QString stoppable(const QString& command);

// ---- Properties: sizes and counts worked out on the server ----
struct Props {
    QString path;
    bool ok = false;
    QString type;               // "directory", "regular file", "symbolic link", ...
    qint64 bytes = 0;           // the whole folder for a folder (du -sb), the file's size otherwise
    qint64 diskBytes = 0;       // the space it takes on disk (du -sk * 1024)
    qint64 files = 0, folders = 0;   // inside a folder, all the way down
    QString owner, group;
    int mode = 0;               // permission bits (0755)
    QString modeText;           // "drwxr-xr-x"
    QDateTime modified, accessed;
    QString linkTarget;         // a symbolic link's target
    bool closed = false;        // a folder this user may not look into: what it holds isn't known
    qint64 freeBytes = -1, diskTotal = -1;   // the drive it's on
    QString mountPoint;
};
QString propsCommand(const QStringList& paths);
QList<Props> parseProps(const QString& output);

// ---- The details pane ----
struct Details {
    QString owner, group, modeText;                               // "jellyfin", "media", "-rw-r--r--"
    bool writable = false;                                        // by the user signed in
};
QString detailsCommand(const QString& path);
Details parseDetails(const QString& output);
// The size of everything in a folder, in one pass that gives up after `seconds` (nothing is printed then).
QString folderSizeCommand(const QString& path, int seconds);
bool parseFolderSize(const QString& output, qint64* bytes);

// ---- Copy, move, duplicate ----
// Each item to its full new path (from, to), only where nothing is there at that moment: a file that came since the
// folder was listed is never written over. `over`: the new paths the user chose Replace for; a folder onto a folder of
// that name is merged into it. Prints "FAIL\t<from>" for each that didn't work; exit code 1 then.
// What Replace takes away is in the Trash afterwards (parseTrashed): the item itself, or for a merge one item "<folder>
// (Replaced Files)" with all of them. A drive without a Trash: nothing is replaced, except with forGood (that was agreed to).
QString copyPairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over = {}, bool forGood = false);
QString movePairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over = {}, bool forGood = false);
// Only looks: prints "TRASH\t1" when what is in this folder can go to a Trash.
QString hasTrashCommand(const QString& folder);
// What a copy or a move comes to, looked up before it starts: whether it stays on the same drive (a move is only a new
// name then), how much the items hold, and the room where they go. -1: not known.
struct Room {
    bool sameDrive = false;
    qint64 bytes = -1;          // of all files; how far the copy is goes by it
    qint64 needed = -1;         // on the disk: less for a file with holes in it
    qint64 free = -1;
    QString mount;              // of the drive they go to
    bool enough() const { return sameDrive || needed < 0 || free < 0 || needed <= free; }
};
QString sameDriveCommand(const QStringList& sources, const QString& destFolder);   // quick; its answer is in parseRoom()
QString roomCommand(const QStringList& sources, const QString& destFolder, bool patient = false);   // patient: adds up for as long as it takes
QString freeRoomCommand(const QString& folder);            // only free and mount
Room parseRoom(const QString& output);
// The same command, with a line "AT\t<bytes>" every second: how much of the new items is there by now. It only looks:
// what the command does stays as it is.
QString watched(const QString& command, const QString& destFolder, const QStringList& targets);
// The last of those lines after `from` (moved on to the end): -1: none came.
qint64 lastAt(const QByteArray& output, qsizetype* from);
// Which of these names are already in the folder: prints each one found on its own line.
QString existingCommand(const QString& folder, const QStringList& names);
// "Movie.mkv" -> "Movie (Copy).mkv", then "Movie (Copy 2).mkv" ...; or "Movie (2).mkv" ... (keepBoth): the first
// not in taken. A folder's name keeps all its dots.
QString freeName(const QString& name, const QStringList& taken, bool isDir, bool copyWording);

// ---- Trash (the freedesktop.org Trash, as Ubuntu's own file manager keeps it) ----
struct TrashItem {
    QString trashDir;           // ~/.local/share/Trash, or <drive>/.Trash-<uid>
    QString name;               // its name in files/
    QString originalPath;
    QDateTime deleted;
    qint64 bytes = 0;
    bool isDir = false;
};
// To the Trash of the drive each item is on: only a new name there. Prints for each item one of
//   MOVED <name in the Trash> <Trash> <path>, FAIL <path>,
//   NOTRASH <the server's words> <path>: its drive has no Trash and gets none, so it stayed (exit code NoTrash when nothing
//   else was wrong). copying: that was agreed to. Then all of them go to the home Trash, copied whole before the original
//   goes: roomCommand first.
QString trashCommand(const QStringList& paths, bool copying = false);
inline constexpr int NoTrash = 3;
struct Trashed {
    QList<TrashItem> moved;     // trashDir, name and originalPath: enough for restoreCommand
    QStringList stayed;
    QString why;                // of the first one that stayed: "mkdir: ... Permission denied"
};
Trashed parseTrashed(const QString& output);
QString trashListCommand();
// Which drives are mounted at or below a folder: one line "MOUNT<tab><where>" each. (Links in its path are followed.)
QString mountedInCommand(const QString& folder);
QStringList parseMountedIn(const QString& output);
// The first folder that this user may not empty, looked at before a folder is deleted for good: one line "NO<tab><where>".
// (Else half of it would be gone before the server says no.)
QString mayNotEmptyCommand(const QString& folder);
QString parseMayNotEmpty(const QString& output);
// Why an item is never moved, renamed or deleted: the home folder of who is signed in (the key is in it), what holds it,
// and the folders of the system itself. Empty: it may.
QString staysPut(const QString& path, const QString& home);
QString trashCountCommand();                                      // prints how many there are (quick: no sizes)
QList<TrashItem> parseTrashList(const QString& output);
// Back where it was (not over a file that's there now: the restore then fails and says so).
QString restoreCommand(const QList<TrashItem>& items);
// Beside what has their name now: "Film (from the Trash).mkv". Prints AS <where it was> TAB <its path now> for each.
QString restoreBesideCommand(const QList<TrashItem>& items);
QString deleteFromTrashCommand(const QList<TrashItem>& items);   // gone for good (Empty Trash: every item listed)

// ---- Archives ----
enum class ArchiveKind { Zip, TarGz };
// Into folder/<archiveName>, holding the named items of folder.
QString compressCommand(const QString& folder, const QStringList& names, const QString& archiveName, ArchiveKind kind);
bool isArchive(const QString& name);
QString archiveBaseName(const QString& name);                     // "Show.S01.tar.gz" -> "Show.S01"
// Into destFolder (made if needed).
QString extractCommand(const QString& archive, const QString& destFolder);

// ---- Permissions and owner ----
// The rights to give and to take away (0400: the owner reads, ... 0001: the others run); all others stay as they are.
struct Rights {
    int add = 0, remove = 0;
    bool isEmpty() const { return add == 0 && remove == 0; }
};
// With everything inside (recursive), "run" is given to folders and programs only, never to a plain file.
QString chmodCommand(const QStringList& paths, const Rights& r, bool recursive);
QString chownCommand(const QStringList& paths, const QString& owner, const QString& group, bool recursive);
// The rights and owners as they are, and the command that gives them back (empty: more items than kRightsKept).
inline constexpr int kRightsKept = 3000;
QString rightsNowCommand(const QStringList& paths, bool recursive);
QString rightsBackCommand(const QByteArray& now);
QString modeText(int mode, bool isDir);                            // 0755 -> "rwxr-xr-x" (with d first for a folder)

// ---- Search below a folder ----
struct Found {
    QString relPath;            // from the folder searched: "Movies/Alien (1979)/Alien.mkv"
    bool isDir = false;
    bool isLink = false;
    qint64 size = 0;
    QDateTime modified;
};
// What was typed as patterns, one for each word: "*.mkv", "part" (anywhere in the name: "*part*"), "two words" in
// quotation marks as one. A name has to match all of them, in any order; large and small letters are the same.
QStringList searchPatterns(const QString& text);
bool matchesAll(const QStringList& patterns, const QString& name);
// The letters of a name that the words were found in: (start, length), for marking them.
QList<QPair<int, int>> foundIn(const QStringList& patterns, const QString& name);
QString searchCommand(const QString& folder, const QString& text, bool hidden, int limit);
QList<Found> parseSearch(const QString& output);

// The server's own words ("mv: cannot move ...: Permission denied") as a sentence; what isn't known stays as it is.
QString plainWhy(const QString& raw);

// ---- Free space where the folder is ----
QString freeSpaceCommand(const QString& folder);
bool parseFreeSpace(const QString& output, qint64* freeBytes, qint64* totalBytes);
// Asked over this connection, for a folder that needn't be there yet. -1: not known.
// drive: where that drive begins ("/drive1"), the same for folders that share its room.
qint64 freeSpace(SshSession& s, QString folder, QString* drive = nullptr);

}  // namespace core::remote
