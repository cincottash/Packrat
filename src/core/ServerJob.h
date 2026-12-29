// A command that changes something on the server and has to reach its end there, whatever happens to the connection: a
// phone that is locked cuts it, and "docker compose up" that ends halfway leaves a container stopped with no new one
// in its place. The command runs by itself on the server; the connection only reads along what it writes, can come back
// to it later, and can end it if it's asked to.
//
// Each has a folder of its own in the server's /tmp while it runs (packrat-<id>), for its output and how it ended.
#pragma once

#include <QByteArray>
#include <QString>

namespace core::job {

QString newId();

// Starts the command and gives its output as it comes, then ends with the command's own exit code.
QString startCommand(const QString& id, const QString& command);
// The same output from its beginning, of one started before: after the connection was lost.
QString followCommand(const QString& id);
// Ends it, with all it has started. What it says: see Stop.
QString stopCommand(const QString& id, bool sudo);
// Takes its folder away, once how it ended is known here.
QString forgetCommand(const QString& id);
// The command, for whoever doesn't come back to it: it reaches its end all the same, and nothing of it stays.
QString toTheEnd(const QString& command);

// Goes into a script before the part that must not be stopped halfway ("docker compose up", after its downloads).
QString noStopFromHere();

bool began(const QByteArray& output);          // it was started on the server
bool isGone(const QByteArray& output);         // followCommand: the server knows nothing of it (any more)
QByteArray text(const QByteArray& output);     // what the command itself wrote
constexpr int kStopped = 130;                  // the exit code of one that was stopped

enum class Stop { Stopped, TooLate, Gone };    // TooLate: it is past noStopFromHere(), or may not be stopped
Stop stopAnswer(const QByteArray& output);

}  // namespace core::job
