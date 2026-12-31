// A box only its password opens: what a backup keeps of passwords and keys. The key is made from the password with scrypt
// (slow on purpose: guessing takes long), the contents are locked with AES-256-GCM, which also tells when a single bit was
// changed. Both are OpenSSL's; each box has its own random salt and nonce. Without the password nobody opens it, and neither
// does this app.
#pragma once

#include <QByteArray>
#include <QString>

namespace core::sealed {

// Nothing: it couldn't be made (*why).
QByteArray seal(const QByteArray& contents, const QString& password, QString* why = nullptr);

enum class Answer {
    Open,
    WrongPassword,
    Damaged,          // it isn't as it was written
    NotOurs,          // something else, or made by a newer version
    Failed            // this computer couldn't (no memory left for it)
};
Answer open(const QByteArray& box, const QString& password, QByteArray* contents);
QString textOf(Answer a);

}  // namespace core::sealed
