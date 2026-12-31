// The app's own settings and lists (settings.json, channels.json, staging.json, ...), as the user left them.
//
// One that is there but can't be read now is never written over: the app would go on with nothing in it, and the next save
// would put that in its place, without a word. And a damaged one is copied beside itself before a new one is written.
#pragma once

#include <QJsonObject>
#include <QString>

#include <functional>

namespace core::kept {

enum class Was {
    New,       // there is none yet
    Fine,
    Shut,      // it is there and can't be opened: write() refuses it until it could be read
    Damaged    // it isn't what the app writes: a copy of it is kept as "<name>.broken-<date>"
};

QJsonObject read(const QString& path, Was* was = nullptr);
// The whole file or nothing. False also for one that read() couldn't open. Why it couldn't be written is told (once, until it
// can be again), or put into why, for one who tells it.
bool write(const QString& path, const QByteArray& text, QString* why = nullptr);

// Who tells the user (from the main thread). What went wrong before there was somebody is told then.
void setTeller(std::function<void(const QString&)> tell);
QStringList takeUntold();

}  // namespace core::kept
