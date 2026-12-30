#include "ReadOnly.h"

#include "Asks.h"
#include "FileIcons.h"
#include "Themes.h"
#include "core/Ssh.h"

#include <QAction>
#include <QComboBox>
#include <QIconEngine>
#include <QPainter>

namespace {
// Drawn anew each time, so it has the colors of the theme there is.
class Padlock : public QIconEngine {
public:
    void paint(QPainter* p, const QRect& r, QIcon::Mode, QIcon::State) override { icons::paint(p, QStringLiteral("lock"), QRectF(r), ReadOnly::color()); }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        paint(&p, pm.rect(), mode, state);
        return pm;
    }
    QIconEngine* clone() const override { return new Padlock(*this); }
};
}  // namespace

ReadOnly& ReadOnly::all()
{
    static ReadOnly one;
    return one;
}

QString ReadOnly::why(const QString& server) { return core::SshSession::isReadOnly(server) ? core::SshSession::readOnlyText(server) : QString(); }

void ReadOnly::set(const QString& server, bool on)
{
    if (core::SshSession::isReadOnly(server) == on) return;
    core::SshSession::setReadOnly(server, on);
    emit changed(server);
}

void ReadOnly::rename(const QString& from, const QString& to)
{
    if (from == to) return;
    core::SshSession::renameReadOnly(from, to);
    emit renamed(from, to);
}

bool ReadOnly::mayTurnOff(QWidget* parent, const QString& server)
{
    return asks::sure(parent, {QStringLiteral("Let Packrat change things on “%1” again?").arg(server),
                               QStringLiteral("Files there can be changed and deleted from here then, and its containers started and stopped."),
                               QStringLiteral("Turn Off"), false, QStringLiteral("Turn Read Only Off?")});
}

void ReadOnly::addWork(QObject* page, std::function<QString(const QString& server)> doing) { m_work << Work{page, std::move(doing)}; }

QString ReadOnly::whyNotOn(const QString& server) const
{
    for (const Work& w : m_work)
        if (const QString now = w.page ? w.doing(server) : QString(); !now.isEmpty())
            return QStringLiteral("Something is being changed there right now (%1). Wait for it, or stop it.").arg(now);
    return {};
}

QIcon ReadOnly::padlock() { return QIcon(new Padlock); }

QColor ReadOnly::color() { return themes::now() ? QColor(themes::now()->c(QStringLiteral("warn"))) : QColor(Qt::darkYellow); }

void ReadOnly::mark(QComboBox* servers)
{
    const auto show = [servers] {
        for (int i = 0; i < servers->count(); ++i) servers->setItemIcon(i, core::SshSession::isReadOnly(servers->itemData(i).toString()) ? padlock() : QIcon());
    };
    show();
    if (servers->property("padlocks").toBool()) return;
    servers->setProperty("padlocks", true);
    connect(&all(), &ReadOnly::changed, servers, show);
}

void ReadOnly::mark(QAction* entry, const QString& server)
{
    if (core::SshSession::isReadOnly(server)) entry->setIcon(padlock());
}
