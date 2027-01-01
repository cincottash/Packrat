#include "SentFiles.h"

#include "AppData.h"
#include "core/KeptFile.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {
constexpr int kMost = 20000;   // the oldest ones are forgotten beyond this
constexpr qint64 kAgain = -1;
}

SentFiles& SentFiles::all()
{
    static SentFiles one;
    return one;
}

void SentFiles::look()
{
    const QString file = QDir(appdata::folder()).filePath(QStringLiteral("transfer.json"));
    if (file == m_file) return;
    m_file = file;
    m_all.clear();
    m_names.clear();
    const QJsonObject all = core::kept::read(file);
    for (const QJsonValue& v : all.value(QLatin1String("sent")).toArray()) {
        const QJsonObject o = v.toObject();
        const One one{o.value(QLatin1String("to")).toString(), o.value(QLatin1String("name")).toString(), qint64(o.value(QLatin1String("size")).toDouble()),
                      QDateTime::fromString(o.value(QLatin1String("when")).toString(), Qt::ISODate)};
        m_all.insert(one.to, one);
        m_names.insert(one.name, one.to);   // (the oldest first in the file)
    }
}

void SentFiles::save() const
{
    QList<One> list = m_all.values();
    std::sort(list.begin(), list.end(), [](const One& a, const One& b) { return a.when < b.when; });
    QJsonArray a;
    for (qsizetype i = qMax<qsizetype>(0, list.size() - kMost); i < list.size(); ++i) {
        const One& o = list.at(i);
        a.append(QJsonObject{{QStringLiteral("to"), o.to}, {QStringLiteral("name"), o.name}, {QStringLiteral("size"), double(o.size)}, {QStringLiteral("when"), o.when.toString(Qt::ISODate)}});
    }
    core::kept::write(m_file, QJsonDocument(QJsonObject{{QStringLiteral("sent"), a}}).toJson(QJsonDocument::Indented));
}

const SentFiles::One* SentFiles::sentTo(const QString& to, qint64 size)
{
    look();
    const auto i = m_all.constFind(to);
    return i != m_all.cend() && i->size == size ? &*i : nullptr;
}

const SentFiles::One* SentFiles::sentAs(const QString& name, qint64 size)
{
    look();
    const auto i = m_names.constFind(name);
    return i == m_names.cend() ? nullptr : sentTo(*i, size);
}

QStringList SentFiles::under(const QString& folder)
{
    look();
    QStringList l;
    for (auto it = m_all.cbegin(); it != m_all.cend(); ++it)
        if (it.key().startsWith(folder)) l << it.key().mid(folder.size());
    return l;
}

void SentFiles::add(const QList<One>& files)
{
    if (files.isEmpty()) return;
    look();
    for (const One& o : files) {
        m_all.insert(o.to, o);
        m_names.insert(o.name, o.to);
    }
    save();
    emit changed();
}

// (Kept as files of a size that no file has: they count as not sent, here and in Staging, also after a restart.)
void SentFiles::sendAgain(const QList<One>& files)
{
    QList<One> list = files;
    for (One& o : list) o.size = kAgain;
    add(list);
}

bool SentFiles::wantsAgain(const QString& to)
{
    look();
    const auto i = m_all.constFind(to);
    return i != m_all.cend() && i->size == kAgain;
}

void SentFiles::forget(const QStringList& to)
{
    look();
    bool any = false;
    for (const QString& t : to) {
        const auto i = m_all.constFind(t);
        if (i == m_all.cend()) continue;
        if (m_names.value(i->name) == t) m_names.remove(i->name);
        m_all.erase(i);
        any = true;
    }
    if (!any) return;
    save();
    emit changed();
}
