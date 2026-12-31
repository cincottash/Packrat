#include "Tray.h"

#include "Themes.h"

#include <QIcon>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include <QSystemTrayIcon>

#include <utility>

namespace {

std::unique_ptr<Tray>& current()
{
    static std::unique_ptr<Tray> t;
    return t;
}

// The app's icon, with a dot at its lower right while something runs (or failed).
QIcon drawn(const QString& dot)
{
    QIcon icon;
    for (const int px : {16, 20, 24, 32, 40, 48, 64}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        QSvgRenderer(px <= 24 ? QStringLiteral(":/icon_small.svg") : QStringLiteral(":/icon.svg")).render(&p);
        if (!dot.isEmpty()) {
            const themes::Theme* t = themes::now();
            const QColor c = t ? QColor(t->c(dot == QLatin1String("err") ? QStringLiteral("err") : QStringLiteral("accent"))) : QColor(0x3b, 0x82, 0xf6);
            const double d = px * 0.44, gap = px * 0.07;
            const QRectF r(px - d, px - d, d, d);
            p.setCompositionMode(QPainter::CompositionMode_Clear);   // a ring of the taskbar between the icon and the dot
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::black);
            p.drawEllipse(r.adjusted(-gap, -gap, gap, gap));
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.setBrush(c);
            p.drawEllipse(r);
        }
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

class SystemTray : public Tray {
public:
    SystemTray()
    {
        m_icon.setIcon(drawn(QString()));
        QObject::connect(&m_icon, &QSystemTrayIcon::messageClicked, this, [this] { noteClicked(); });
        QObject::connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason why) {
            if (why == QSystemTrayIcon::Trigger) emit opened();      // (a double-click begins with one)
        });
    }
    ~SystemTray() override { m_icon.hide(); }                        // else it stays beside the clock until the pointer is over it
    bool available() const override { return QSystemTrayIcon::isSystemTrayAvailable(); }
    void setShown(bool shown) override
    {
        if (m_icon.isVisible() != shown) m_icon.setVisible(shown);
    }
    bool isShown() const override { return m_icon.isVisible(); }
    void setState(const QString& dot, const QString& tip) override
    {
        if (dot != m_dot) m_icon.setIcon(drawn(m_dot = dot));
        if (const QString t = tip.left(120); t != m_icon.toolTip()) m_icon.setToolTip(t);   // (Windows takes 127 letters)
    }
    void setMenu(QMenu* menu) override { m_icon.setContextMenu(menu); }

protected:
    void show(const Note& n) override
    {
        if (!m_icon.isVisible()) return;
        if (n.tone == QLatin1String("err")) m_icon.showMessage(n.title, n.text, QSystemTrayIcon::Warning, 10000);
        else m_icon.showMessage(n.title, n.text, drawn(QString()), 8000);
    }

private:
    QSystemTrayIcon m_icon;
    QString m_dot;
};

}  // namespace

Tray* Tray::it()
{
    if (!current()) current() = std::make_unique<TrayStandIn>();
    return current().get();
}

void Tray::use(std::unique_ptr<Tray> t) { current() = std::move(t); }

std::unique_ptr<Tray> Tray::real()
{
    if (QStringLiteral(APP_NAME).endsWith(QLatin1String("-test"))) return std::make_unique<TrayStandIn>();   // never on the screen of the one who tests
    return std::make_unique<SystemTray>();
}

void Tray::say(const Note& n)
{
    m_last = n;
    show(n);
}

void Tray::noteClicked()
{
    const auto open = m_last.open;                                   // (it may say something new)
    if (open) open();
}
