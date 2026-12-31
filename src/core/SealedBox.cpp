#include "SealedBox.h"

#include <QCryptographicHash>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <memory>

namespace core::sealed {

namespace {

// magic, how the key is made (1: scrypt), scrypt's log2(N), r and p, salt, nonce, 8 bytes that tell a wrong password from a
// damaged box, and 8 bytes of the SHA-256 of everything before them. All of it is part of what GCM vouches for.
const QByteArray kMagic("PACKRAT SEALED 1\n");
constexpr int kSalt = 16, kNonce = 12, kCheck = 8, kSum = 8, kTag = 16, kKey = 32;
constexpr int kLogN = 17, kR = 8, kP = 1;             // 128 MB of memory and about half a second
const qsizetype kHeader = kMagic.size() + 4 + kSalt + kNonce + kCheck + kSum;
constexpr qsizetype kPiece = 1 << 24;                 // (OpenSSL counts in int)

struct Derived {
    QByteArray bytes = QByteArray(kKey + kCheck, '\0');
    ~Derived() { OPENSSL_cleanse(bytes.data(), size_t(bytes.size())); }
    const uchar* key() const { return reinterpret_cast<const uchar*>(bytes.constData()); }
    QByteArray check() const { return bytes.mid(kKey); }
};

// The second 32 bytes scrypt gives say nothing about the first ones, so a few of them may stand in the open.
bool derive(const QString& password, const QByteArray& salt, int logN, int r, int p, Derived* d)
{
    QByteArray pass = password.normalized(QString::NormalizationForm_C).toUtf8();   // (é typed in two ways is one password)
    const bool ok = EVP_PBE_scrypt(pass.constData(), size_t(pass.size()), reinterpret_cast<const uchar*>(salt.constData()), size_t(salt.size()), quint64(1) << logN,
                                   quint64(r), quint64(p), quint64(768) << 20, reinterpret_cast<uchar*>(d->bytes.data()), size_t(d->bytes.size())) == 1;
    OPENSSL_cleanse(pass.data(), size_t(pass.size()));
    return ok;
}

QByteArray sumOf(const QByteArray& b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256).left(kSum); }

using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

}  // namespace

QByteArray seal(const QByteArray& contents, const QString& password, QString* why)
{
    const auto fail = [why](const QString& text) {
        if (why) *why = text;
        return QByteArray();
    };
    if (password.isEmpty()) return fail(QStringLiteral("There is no backup password."));
    QByteArray salt(kSalt, '\0'), nonce(kNonce, '\0');
    if (RAND_bytes(reinterpret_cast<uchar*>(salt.data()), kSalt) != 1 || RAND_bytes(reinterpret_cast<uchar*>(nonce.data()), kNonce) != 1)
        return fail(QStringLiteral("This computer gave no random numbers."));
    Derived d;
    if (!derive(password, salt, kLogN, kR, kP, &d)) return fail(QStringLiteral("There isn't enough memory to lock it."));
    QByteArray box = kMagic;
    box += char(1);
    box += char(kLogN);
    box += char(kR);
    box += char(kP);
    box += salt + nonce + d.check();
    box += sumOf(box);
    const QByteArray header = box;

    Ctx c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0;
    if (!c || EVP_EncryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, d.key(), reinterpret_cast<const uchar*>(nonce.constData())) != 1
        || EVP_EncryptUpdate(c.get(), nullptr, &n, reinterpret_cast<const uchar*>(header.constData()), int(header.size())) != 1)
        return fail(QStringLiteral("It couldn't be locked."));
    box.resize(header.size() + contents.size() + kTag);
    auto* to = reinterpret_cast<uchar*>(box.data()) + header.size();
    for (qsizetype at = 0; at < contents.size(); at += kPiece) {
        if (EVP_EncryptUpdate(c.get(), to, &n, reinterpret_cast<const uchar*>(contents.constData()) + at, int(qMin(kPiece, contents.size() - at))) != 1)
            return fail(QStringLiteral("It couldn't be locked."));
        to += n;
    }
    uchar rest[32];
    if (EVP_EncryptFinal_ex(c.get(), rest, &n) != 1 || n != 0 || EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, kTag, to) != 1)
        return fail(QStringLiteral("It couldn't be locked."));
    return box;
}

Answer open(const QByteArray& box, const QString& password, QByteArray* contents)
{
    contents->clear();
    if (!box.startsWith(kMagic)) {
        // One that was ours: only its first letters are different.
        return box.size() >= kHeader + kTag && box.mid(kHeader - kSum, kSum) == sumOf(kMagic + box.mid(kMagic.size(), kHeader - kSum - kMagic.size())) ? Answer::Damaged : Answer::NotOurs;
    }
    if (box.size() < kHeader + kTag) return Answer::Damaged;
    const QByteArray header = box.left(kHeader);
    if (header.right(kSum) != sumOf(header.left(kHeader - kSum))) return Answer::Damaged;
    const int at = int(kMagic.size()), how = uchar(header.at(at)), logN = uchar(header.at(at + 1)), r = uchar(header.at(at + 2)), p = uchar(header.at(at + 3));
    // (No box makes this computer work for hours, or take all of its memory.)
    if (how != 1 || logN < 14 || logN > 19 || r < 1 || r > 8 || p < 1 || p > 4) return Answer::NotOurs;
    const QByteArray salt = header.mid(at + 4, kSalt), nonce = header.mid(at + 4 + kSalt, kNonce), check = header.mid(at + 4 + kSalt + kNonce, kCheck);
    Derived d;
    if (password.isEmpty()) return Answer::WrongPassword;
    if (!derive(password, salt, logN, r, p, &d)) return Answer::Failed;
    if (CRYPTO_memcmp(d.bytes.constData() + kKey, check.constData(), kCheck) != 0) return Answer::WrongPassword;

    Ctx c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0;
    if (!c || EVP_DecryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, d.key(), reinterpret_cast<const uchar*>(nonce.constData())) != 1
        || EVP_DecryptUpdate(c.get(), nullptr, &n, reinterpret_cast<const uchar*>(header.constData()), int(header.size())) != 1)
        return Answer::Failed;
    const qsizetype size = box.size() - kHeader - kTag;
    QByteArray out(size, '\0');
    auto* to = reinterpret_cast<uchar*>(out.data());
    for (qsizetype i = 0; i < size; i += kPiece) {
        if (EVP_DecryptUpdate(c.get(), to, &n, reinterpret_cast<const uchar*>(box.constData()) + kHeader + i, int(qMin(kPiece, size - i))) != 1) return Answer::Damaged;
        to += n;
    }
    QByteArray tag = box.right(kTag);
    uchar rest[32];
    // Nothing of it is given out before all of it is known to be as it was written.
    if (EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, kTag, tag.data()) != 1 || EVP_DecryptFinal_ex(c.get(), rest, &n) != 1) {
        OPENSSL_cleanse(out.data(), size_t(out.size()));
        return Answer::Damaged;
    }
    *contents = out;
    return Answer::Open;
}

QString textOf(Answer a)
{
    switch (a) {
    case Answer::Open: return {};
    case Answer::WrongPassword: return QStringLiteral("That isn't the password this backup was locked with.");
    case Answer::Damaged: return QStringLiteral("The passwords in this backup are damaged: the file isn't as it was written.");
    case Answer::NotOurs: return QStringLiteral("This isn't a file with passwords from Packrat, or a newer version made it.");
    case Answer::Failed: return QStringLiteral("There isn't enough memory to open it. Close a few programs and try again.");
    }
    return {};
}

}  // namespace core::sealed
