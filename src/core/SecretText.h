// The passwords in a config file: found by their names (DB_PASSWORD, api_key, --token) and by how they look (a private key,
// a password in an address), so that a backup can leave them out and put them back later. Pure text, no files here.
//
// What is left out is only the value: its name, its quotes and everything around it stay, so the file can be read and
// compared as before. When in doubt it is left out: a password too many is typed once more, one too few is lying around.
#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <optional>

namespace core::secrettext {

inline constexpr QLatin1String kLeftOut("PACKRAT_LEFT_OUT");

enum class Kind { Env, Yaml, Conf, Unit, Json };             // Unit: systemd's
Kind kindOf(const QString& path);

// How a value stands in its file: what it is put back in as.
enum class Style { Plain, Double, Single, Block, Item, Inline };   // Block: lines of their own (YAML's |); Item: "- NAME=value"; Inline: in the middle of a line

struct Left {
    QString key;                 // "MYSQL_PASSWORD"; "private key", "password in an address" for one without a name
    int n = 0;                   // which one with that name in the file, from 0
    Style style = Style::Plain;
    bool operator==(const Left&) const = default;
};
struct Span : Left {
    qsizetype at = 0, length = 0;
};
QList<Span> find(Kind kind, const QString& text);            // in their order, none over another

struct Without {
    QString text;                                            // with kLeftOut in place of each value
    QList<Left> left;                                        // in the order of the marks
};
Without leaveOut(Kind kind, const QString& text);

// Back in: a value, as it is written in the file, for each mark in the text. Nothing: there aren't as many as marks.
std::optional<QString> putBack(const QString& text, const QStringList& written);
qsizetype marks(const QString& text);

// The values a file has now, as they are written there: to put them into another version of it. Only one that is written in
// the same way, or is the same in every way, is taken.
struct Written {
    QString text;
    Style style = Style::Plain;
};
class Values {
public:
    Values() = default;
    Values(Kind kind, const QString& text);
    std::optional<QString> of(const Left& l) const;
    bool isEmpty() const { return m_all.isEmpty(); }

private:
    QHash<QPair<QString, int>, Written> m_all;
};
// A password as it was typed, written so that the program reads it as just that. Nothing: it can't be written there (*why).
// compose: Docker Compose reads the file, for which a $ has a meaning of its own.
std::optional<QString> write(const QString& typed, const Left& l, Kind kind, bool compose, QString* why = nullptr);

bool isSecretName(const QString& name);                      // "DB_PASSWORD": yes; "PASSWORD_MIN_LENGTH": no
// JSON (what Nginx Proxy Manager says about its hosts): every value with such a name, at any depth.
QByteArray leaveOutOfJson(const QByteArray& json, int* howMany = nullptr);

}  // namespace core::secrettext
