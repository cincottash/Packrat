// Numbers shown to the user, in the system's number format, each with its unit.
#pragma once

#include <QDateTime>
#include <QString>

namespace core::fmt {

// The units chosen in View > Units, used where no unit is passed (the app sets them at start and when they change).
// data: "auto", "KB", "MB", "GB" or "TB"; speed: "auto", "KB/s", "MB/s" or "Mbit/s".
void setUnits(const QString& data, const QString& speed);
QString dataUnit();
QString speedUnit();

// unit: "auto", "KB", "MB", "GB" or "TB"; empty: the unit chosen in View > Units > Data
QString size(qint64 bytes, const QString& unit = QString());
// unit: "auto", "KB/s", "MB/s" or "Mbit/s"; empty: the unit chosen in View > Units > Speed
QString speed(double bytesPerSecond, const QString& unit = QString());
QString percent(double hundredths, int decimals = 0);   // "6%", "1.9%"
QString length(int seconds);              // "0:58", "18:42", "1:02:03"
QString timeLeft(qint64 seconds);         // "~45 s", "~12 min", "~1 h 12 min", "~2 d 3 h"
// When a file was changed, as short as it can be said: "Today 9:12 PM", "Yesterday", "Dec 6", "Dec 6, 2024" (the day before
// the month where the system writes it so). now: for the tests.
QString when(const QDateTime& t, const QDateTime& now = {});
// The same with room for all of it: "December 6, 2:01 AM", "December 6, 2024, 2:01 AM".
QString moment(const QDateTime& t, const QDateTime& now = {});
QString count(qint64 n);                  // "1,234" (the system's thousands separator)
QString countOf(qint64 n, const QString& one, const QString& many);   // "1 video", "3 videos"
// A path or a file's name for a label that wraps: it may go on in the next line after a \, /, ., _ or -, and anywhere
// in a very long word. Without that, a long path makes its label (and with it the whole column) as wide as itself.
QString breakable(const QString& path);

}  // namespace core::fmt
