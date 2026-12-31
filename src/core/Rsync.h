// rsync, run through WSL on Windows (which has no rsync of its own) and directly on Linux: the command line, Windows
// paths as WSL sees them, and rsync's progress lines read back.
#pragma once

#include <QString>
#include <QStringList>

namespace core::rsync {

// D:\Media\Ready -> /mnt/d/Media/Ready (WSL's view of a Windows drive). A path that's already a Unix one is kept.
QString wslPath(const QString& windowsPath);
QString windowsPath(const QString& wslPath);   // the other way round; what isn't on a Windows drive is kept

struct Options {
    QString source;            // a local folder (Windows path); its contents are sent
    QString destination;       // "user@host:/path" or a local folder (Windows path)
    int port = 22;             // for a server
    QString identity;          // the key ssh signs in with ("~/.ssh/packrat_ed25519", as WSL sees it); empty: ssh's own
    bool dryRun = false;       // list what would be sent, send nothing: a line for each file that differs (parseItem)
    bool removeSent = false;   // take sent files out of the source folder
    QStringList leaveOut;      // files not sent, relative to the source ("Show/S01/E01.mkv")
    // (What is half-sent always waits in a folder of its own beside the file, never under the file's name.)
    // Written once more, also what is there with the same size and date. The file there is only replaced once the new one is
    // complete, and is kept beside it: its name with replacedAs behind it.
    bool again = false;
    QString replacedAs;
    // What is there under a file's name stays as it is, whatever it is.
    bool keepThere = false;
    QStringList only;          // these files and no others; their names go to rsync's input (onlyList)
};
QByteArray onlyList(const Options& o);
QStringList rsyncArgs(const Options& o);   // rsync's own arguments
// The arguments for wsl.exe: "--exec rsync ..." (no shell in between, so names with spaces and quotes are safe).
QStringList wslArgs(const Options& o);
// What this system runs: wsl.exe with wslArgs() on Windows, rsync itself with rsyncArgs() elsewhere.
QString program();
QStringList programArgs(const Options& o);

struct Progress {
    qint64 bytes = 0;          // sent so far
    int percent = 0;
    QString speed;             // as rsync writes it: "11.23MB/s"
    QString timeLeft;          // "0:01:23"
    QString after;             // a file's name that came right behind it, in the same line
};
// One line of --info=progress2: "  1,234,567  45%   11.23MB/s    0:00:12 (xfr#2, to-chk=5/9)"; rsync 3.5 writes "1,234,567B".
bool parseProgress(const QString& line, Progress* p);
// One line of a dry run: "<f+++++++++ TV/a.mkv" isn't there yet, "<f.s....... b.mkv" is there with another size.
struct Item {
    QString name;
    bool folder = false, isNew = false, otherSize = false, otherDate = false;
};
bool parseItem(const QString& line, Item* item);
// A file's name as rsync prints it: "Am\\#303\\#251lie.mkv" is Amélie.mkv (letters its language settings don't know).
QString printedName(const QString& printed);
double speedOf(const QString& text);       // "11.23MB/s" -> bytes a second (rsync counts in 1024s); 0: not a speed
int secondsOf(const QString& timeLeft);    // "0:01:23" -> 83; -1: not a time
// Of all lines rsync wrote about errors, the one that says what happened (the last ones only sum it up).
QString tellingLine(const QStringList& lines);
// A plain-words reason for rsync's exit code (and that line).
QString explain(int exitCode, const QString& lastErrorLine);

}  // namespace core::rsync
