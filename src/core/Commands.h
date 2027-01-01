// The Console page's saved commands: what is kept of each, a careful guess whether one only looks or changes something, the
// values in braces ("docker logs --tail {Lines} {Container}") put in so that the shell takes each as one word, whatever is in
// it, and the few commands the app comes with. No window and no network here.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

namespace core::commands {

// A command on the schedule of a server (CronTable.h): what it was put there with.
struct Plan {
    bool on = true;                      // Turn Off: kept here, its lines taken out there
    QString server;                      // by name
    QString when;                        // the five fields of a cron line, "0 4 * * 0"
    QString tell = QStringLiteral("fail");   // fail, always, never
    QMap<QString, QString> values;       // of its braces
    QString line;                        // the command as it was put there, with its values
    qint64 told = 0;                     // the last run that was told of (when it started, seconds since 1970)
    bool operator==(const Plan&) const = default;
};

struct Command {
    QString id;                          // eight letters of 0-9a-f, made once: its lines on the server carry it
    QString name, line;                  // as the phone app keeps them ("name", "command")
    QString folder;                      // by name; empty: in none
    bool asks = true;                    // "Asks first": only typed in, Enter by the person runs it
    std::optional<Plan> plan;
    bool operator==(const Command&) const = default;
};

struct Store {
    QStringList folders;                 // their order; one can be empty
    QStringList folded;
    QList<Command> commands;             // in the order they are listed within their folder

    QJsonObject toJson() const;
    // Nothing kept yet (an empty object): the ones the app comes with. media: the server's media folder.
    static Store fromJson(const QJsonObject& o, const QStringList& media = {});
    Command* find(const QString& id);
    const Command* find(const QString& id) const;
    QList<Command> in(const QString& folder) const;
    // To this folder, before the command `before` (empty: at its end).
    void move(const QString& id, const QString& folder, const QString& before);
    void moveFolder(const QString& name, const QString& before);
    void renameFolder(const QString& from, const QString& to);
    void removeFolder(const QString& name);   // its commands go to no folder
    bool operator==(const Store&) const = default;
};

QString newId();
QList<Command> starters(const QStringList& media);      // media: the server's media folders
int missingStarters(const Store& s);
void bringBack(Store* s, const QStringList& media);   // the app's own that were removed; the others stay as they are

// ---- What a line is ----

// What somebody typed or pasted, as one line: "\" at a line's end joins it with the next, as in the shell; a "$ " copied along
// from a page and spaces at the ends go; tabs between the words are spaces.
QString tidy(const QString& pasted);
// Why this can't be a saved command, as a sentence; empty: it can. (Several lines: each line break would run one by itself.)
QString lineProblem(const QString& line);

// One command of a line ("sudo", "apt", "update"), without its quotes.
struct Piece {
    QStringList words;
    bool open = false;                   // a word is only known when it runs ($HOME, *.mkv, $(...))
};
struct Pieces {
    QList<Piece> all;
    bool plain = true;                   // nothing but commands with ; && || | between them
};
Pieces taken(const QString& line);

// Does it only look, for sure? Anything that isn't known as only reading changes something, as far as this can tell.
bool onlyReads(const QString& line);
// Is it only typed in now? A command that doesn't ask, but would with these values ("-delete" for a folder), does.
bool asksNow(const Command& c, const QString& filled);

// ---- Values in braces ----

enum class Kind { Text, Container, Drive, Service, Folder, Lines };
Kind kindOf(const QString& name);
QStringList blanks(const QString& line);          // their names, each once, in their order
// Why this can't be a value; empty: it can.
QString valueProblem(const QString& name, const QString& value);
struct Filled {
    QString line;
    QString problem;                              // a value that can't go where its braces stand
};
Filled fill(const QString& line, const QMap<QString, QString>& values);
// A value as one word for the shell, as it is where nothing in it means anything there.
QString quoted(const QString& value);

}  // namespace core::commands
