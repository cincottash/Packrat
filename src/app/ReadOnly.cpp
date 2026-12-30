#include "ReadOnly.h"

#include "Asks.h"
#include "FileIcons.h"
#include "Themes.h"
#include "core/Ssh.h"

#include <QAction>
#include <QComboBox>
#include <QIconEngine>
#include <QPainter>

#include <cmath>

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

static QColor mixed(const QColor& a, const QColor& b, double part)
{
    const auto mix = [part](int x, int y) { return int(x * part + y * (1 - part)); };
    return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}

QColor ReadOnly::ground()
{
    const themes::Theme* t = themes::now();
    if (!t) return QColor(0xfe, 0xf3, 0xc7);
    const QColor card(t->c(QStringLiteral("card")));
    // (In a light theme the amber for words is a dark brown: thinned out it would be pink.)
    return card.lightnessF() > 0.5 ? QColor(t->c(QStringLiteral("warn_bg"))) : mixed(color(), card, 0.11);
}

QColor ReadOnly::edge()
{
    const themes::Theme* t = themes::now();
    if (!t) return color();
    const QColor card(t->c(QStringLiteral("card")));
    if (std::abs(QColor(t->c(QStringLiteral("border"))).lightnessF() - card.lightnessF()) > 0.6) return color();   // a theme with strong lines
    return card.lightnessF() > 0.5 ? mixed(themes::mark(*t, QStringLiteral("warn")), card, 0.7) : mixed(color(), card, 0.5);
}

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
    if (!core::SshSession::isReadOnly(server)) return;
    if (entry->isCheckable()) entry->setProperty("padlock", true);   // (its tick stands where an icon would: PopMenu draws it at the right end)
    else entry->setIcon(padlock());
}
