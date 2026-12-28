// Config files on the server (docker-compose.yml, .env, Jellyfin's settings): finding them, reading one into an
// editor, and saving it so that nothing can be lost. The commands run over SSH; every one can be tried with a local
// POSIX shell. No GUI here.
#pragma once

#include "Ssh.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::config {

struct ConfigFile {
    QString path;
    qint64 size = 0;
    QDateTime modified;
    bool writable = false;      // by the signed-in user (else the editor only shows it)
    QString name() const { return path.section(QLatin1Char('/'), -1); }
    QString folder() const { return parentRemote(path); }
};

// Prints the config files there are: the compose files of Docker's containers and the .env beside them, the usual
// places of Jellyfin, nginx and DuckDNS, a few system files, and extra (the user's pinned ones). It only reads.
QString findCommand(const QStringList& extra = {});
QList<ConfigFile> parseFound(const QString& output);   // each path once, in the order printed
// Whether a name looks like a config or text file (the file manager offers Edit for it).
bool looksEditable(const QString& name, qint64 size);

constexpr qint64 kMaxBytes = 2 * 1024 * 1024;          // larger files aren't opened in the editor

// A file as it was when it was opened.
struct OpenFile {
    QString path;
    QString text;
    bool crlf = false;          // Windows line ends: kept when it's saved
    bool bom = false;           // a UTF-8 mark at the start: kept too
    bool writable = false;
    QString stamp;              // size, time and inode: tells whether someone else changed it meanwhile
};
// The text of a file's bytes; false (and *error) for a file that isn't UTF-8 text.
bool decode(const QByteArray& bytes, OpenFile* f, QString* error);
QByteArray encode(const OpenFile& f, const QString& text);

bool open(SshSession& s, const QString& path, OpenFile* f, QString* error);

enum class Saved { Yes, ChangedMeanwhile, Failed };
// Saves the text: the new version is sent to a file beside it first, the old one is copied to <name>.before-save,
// and only then the file gets its new content, in place (its owner, permissions and inode stay: a file mounted into
// a Docker container goes on being the same file). A connection that breaks at any point leaves the old or the new
// version, never half of one. force: also when the file was changed by someone else since it was opened.
Saved save(SshSession& s, OpenFile* f, const QString& text, bool force, QString* error);
// Takes the last save back: the file and <name>.before-save change places (so doing it again brings the save back).
bool undoSave(SshSession& s, OpenFile* f, QString* error);
bool hasOlderVersion(SshSession& s, const QString& path);
QString olderVersionOf(const QString& path);           // <path>.before-save

}  // namespace core::config
