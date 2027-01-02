#include "JellyfinPage.h"

#include "CardSnap.h"
#include "JellyFilm.h"
#include "Player.h"
#include "ScrollArea.h"
#include "SettingsDialog.h"

#include "AppData.h"
#include "Asks.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "FileIcons.h"
#include "JellyfinAdmin.h"
#include "JellyfinDetails.h"
#include "JellyfinMedia.h"
#include "JellyfinPlaces.h"
#include "JellyfinSample.h"
#include "LayoutWatch.h"
#include "MenuHelp.h"
#include "Net.h"
#include "SidePanels.h"
#include "TailscaleDialogs.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using namespace core::jelly;
using Kind = DashGrid::Kind;
using P = JellyfinClient;

namespace {

constexpr int kMenuWidth = 160, kMenuLeast = 132, kMenuMost = 320;

QString q(const char* s) { return QString::fromUtf8(s); }

void tone(QWidget* w, const QString& t)
{
    if (w->property("tone").toString() == t) return;
    w->setProperty("tone", t);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

QLabel* label(const QString& text, const char* look = "", bool wrap = true)
{
    auto* l = new QLabel(text);
    if (*look) l->setObjectName(q(look));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(wrap);
    return l;
}

// "10.11.0": "10.11"
QString shortVersion(const QString& v) { return v.section(QLatin1Char('.'), 0, 1); }

// Which place shows such a thing.
QString placeOf(const QString& type)
{
    if (type == QLatin1String("Episode")) return q("episode");
    if (type == QLatin1String("Series") || type == QLatin1String("Season")) return q("show");
    for (const char* t : {"MusicAlbum", "BoxSet", "Playlist", "MusicArtist", "Person"})
        if (type == QLatin1String(t)) return type == QLatin1String("Person") ? q("person") : q("set");
    for (const char* t : {"Folder", "CollectionFolder", "UserView", "PhotoAlbum", "AggregateFolder", "UserRootFolder"})
        if (type == QLatin1String(t)) return q("library");
    return q("title");
}

// The scroll area of a sign-in's card with a button for each server that was found.
class FoundServer : public QPushButton {
public:
    FoundServer(const JellyfinClient::Server& s, QWidget* parent) : QPushButton(parent), m_name(s.name.isEmpty() ? q("Jellyfin") : s.name)
    {
        m_text = QStringLiteral("%1, Jellyfin %2").arg(QUrl(s.address).authority(), shortVersion(s.version));
        setCheckable(true);
        setMinimumHeight(50);
        setAccessibleName(m_name + QLatin1Char(' ') + m_text);
        setToolTip(s.ready ? s.address : q("This Jellyfin is new: its first steps come in the browser."));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette& pal = palette();
        const bool on = isChecked();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(on ? pal.color(QPalette::Highlight) : underMouse() || hasFocus() ? pal.color(QPalette::Highlight) : dash::thin(pal, 0.18));
        p.setBrush(on ? QBrush(pal.color(QPalette::Highlight)) : Qt::NoBrush);
        p.drawRoundedRect(r, 6, 6);
        const QColor ink = on ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::WindowText);
        icons::paint(&p, q("jellyfin"), QRectF(11, (height() - 22) / 2.0, 22, 22), ink);
        QFont f = font();
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(ink);
        const int w = width() - 44 - 10, half = height() / 2;
        p.drawText(QRect(44, half - QFontMetrics(f).height() - 1, w, QFontMetrics(f).height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(m_name, Qt::ElideRight, w));
        QFont small = font();
        small.setPointSizeF(font().pointSizeF() * 0.92);
        p.setFont(small);
        if (!on) p.setPen(dash::tone(pal, q("muted")));
        p.drawText(QRect(44, half, w, QFontMetrics(small).height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(small).elidedText(m_text, Qt::ElideRight, w));
    }
    void enterEvent(QEnterEvent* e) override
    {
        QPushButton::enterEvent(e);
        update();
    }

private:
    QString m_name, m_text;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Signing in

JellySignIn::JellySignIn(JellyfinClient& c, Settings& s, QWidget* parent) : QWidget(parent), m_c(c), m_s(s), m_board(new Dashboard(s, q("jellyfin_signin")))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_board);
    m_board->grid()->setRowHeights(46, 46);
    m_board->add(Kind{.id = q("signin"), .name = q("Sign In to Jellyfin"), .usual = QRect(2, 0, 4, 7), .least = QSize(3, 5), .fill = [this](QVBoxLayout* l) { makeForm(l); }});
    m_board->add(Kind{.id = q("found"), .name = q("Found on Your Network"), .usual = QRect(6, 0, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { makeFound(l); }});
    m_board->start();
    connect(m_board, &Dashboard::changed, this, &JellySignIn::settingsChanged);
    connect(&c, &P::found, this, &JellySignIn::showFound);
    connect(&c, &P::stateChanged, this, [this] {
        if (m_c.isSignedIn()) return;
        busy(false);
        if (!m_c.problem().isEmpty()) say(m_c.problem(), q("err"));
    });
}

void JellySignIn::makeForm(QVBoxLayout* l)
{
    auto* both = new QWidget;
    auto* b = new QVBoxLayout(both);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(0);
    l->addWidget(dash::scrolled(both), 1);
    m_form = new QWidget;
    b->addWidget(m_form);
    auto* v = new QVBoxLayout(m_form);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    const auto field = [v](const char* name, const char* hint) {
        auto* t = label(q(name), "", false);
        v->addWidget(t);
        auto* e = new QLineEdit;
        e->setPlaceholderText(q(hint));
        e->setAccessibleName(q(name));
        t->setBuddy(e);
        v->addWidget(e);
        v->addSpacing(7);
        return e;
    };
    m_server = field("Server", "192.168.1.20 or jellyfin.example.com");
    m_name = field("User Name", "");
    m_password = field("Password", "");
    m_password->setEchoMode(QLineEdit::Password);
    m_server->setText(m_s.jellyfinServer);
    m_name->setText(m_s.jellyfinUser);
    m_stay = new QCheckBox(q("Stay Signed In"));
    m_stay->setChecked(m_s.jellyfinStay);
    m_stay->setToolTip(q("Off: you are signed in only until Packrat closes."));
    v->addWidget(m_stay);
    v->addSpacing(2);
    v->addWidget(label(QStringLiteral("The password goes only to your server. Packrat keeps the sign-in, not the password, in %1.").arg(secrets::where()), "muted"));
    v->addSpacing(8);
    auto* row = new WrapRow(8);
    m_in = new QPushButton(q("Sign In"));
    m_in->setObjectName(q("primary"));
    m_quick = new QPushButton(q("Use Quick Connect"));
    row->addWidget(m_in);
    row->addWidget(m_quick);
    v->addLayout(row);
    v->addSpacing(4);
    m_said = label({}, "muted");
    m_said->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_said);

    // Quick Connect: what to do with the code, the code, and that Packrat waits, in place of the fields.
    m_waiting = new QWidget;
    b->addWidget(m_waiting);
    b->addStretch(1);
    auto* w = new QVBoxLayout(m_waiting);
    w->setContentsMargins(0, 0, 0, 0);
    w->setSpacing(12);
    w->addWidget(label(q("Type this code in Jellyfin on a device where you are signed in. There, click your picture, then Quick Connect.")));
    m_code = label({}, "quickCode", false);
    m_code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    w->addWidget(m_code);
    w->addWidget(label(q("Waiting for you to type it in… The code is good for ten minutes, and you are signed in here as soon as it is typed."), "muted"));
    auto* end = new QHBoxLayout;
    m_cancel = new QPushButton(q("Cancel"));
    end->addWidget(m_cancel);
    end->addStretch(1);
    w->addLayout(end);
    m_waiting->hide();
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_c.stopQuickConnect();
        busy(false);
        m_quick->setFocus();
    });
    connect(m_in, &QPushButton::clicked, this, [this] { press(false); });
    connect(m_quick, &QPushButton::clicked, this, [this] { press(true); });
    connect(m_stay, &QCheckBox::toggled, this, [this](bool on) {
        m_s.jellyfinStay = on;
        emit settingsChanged();
    });
    for (QLineEdit* e : {m_server, m_name, m_password}) {
        connect(e, &QLineEdit::textChanged, this, &JellySignIn::check);
        connect(e, &QLineEdit::textEdited, this, [this] { say({}, {}); });      // what was wrong is being mended
        connect(e, &QLineEdit::returnPressed, this, [this] { press(false); });
    }
    connect(m_server, &QLineEdit::textEdited, this, &JellySignIn::showFound);
    if (!m_c.problem().isEmpty() && !m_c.isSignedIn()) say(m_c.problem(), q("err"));
    check();
}

void JellySignIn::makeFound(QVBoxLayout* l)
{
    auto* in = new QWidget;
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);
    l->addWidget(dash::scrolled(in), 1);
    m_rows = new QVBoxLayout;
    m_rows->setSpacing(6);
    v->addLayout(m_rows);
    m_none = label(q("None yet. A server on another network doesn't answer here: type its address."), "muted");
    v->addWidget(m_none);
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    m_look = new QPushButton(q("Look on the Network"));
    m_look->setToolTip(q("Asks every device on your network whether it is a Jellyfin server."));
    connect(m_look, &QPushButton::clicked, this, [this] {
        m_had = int(m_c.foundServers().size());
        m_asks = true;
        m_c.look(true);
    });
    row->addWidget(m_look);
    m_result = label({}, "muted");                                // beside the button: nothing moves when it comes
    row->addWidget(m_result, 1);
    v->addLayout(row);
    v->addStretch(1);
    showFound();
}

void JellySignIn::showFound()
{
    if (!m_rows) return;
    QStringList now;
    const QList<P::Server> all = m_c.foundServers();
    const QString typed = m_server ? m_server->text().trimmed() : QString();
    for (const P::Server& s : all) now << s.address + s.name + s.version;
    if (now != m_shown) {
        m_shown = now;
        while (QLayoutItem* i = m_rows->takeAt(0)) {
            if (QWidget* w = i->widget()) {
                w->setParent(nullptr);
                w->deleteLater();
            }
            delete i;
        }
        for (const P::Server& s : all) {
            auto* b = new FoundServer(s, nullptr);
            b->setProperty("address", s.address);
            m_rows->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, address = s.address] {
                if (m_server) m_server->setText(address);
                showFound();
                if (m_name) (m_name->text().isEmpty() ? m_name : m_password)->setFocus();
            });
        }
        if (m_server && typed.isEmpty() && !all.isEmpty()) m_server->setText(all.first().address);   // most have only one
    }
    for (int i = 0; i < m_rows->count(); ++i)
        if (auto* b = qobject_cast<QPushButton*>(m_rows->itemAt(i)->widget())) b->setChecked(m_server && m_server->text().trimmed() == b->property("address").toString());
    const int more = int(all.size()) - m_had;
    m_none->setVisible(all.isEmpty());
    if (m_c.isLooking()) m_result->setText(q("Asking the network…"));
    else if (!m_asks) m_result->clear();                          // (looked at the likely places by itself)
    else m_result->setText(all.isEmpty() ? q("No server answered.") : m_had == 0 ? core::fmt::countOf(all.size(), q("server found."), q("servers found.")) : more > 0 ? core::fmt::countOf(more, q("new server found."), q("new servers found.")) : q("Nothing new found."));
    m_look->setEnabled(!m_c.isLooking());
}

void JellySignIn::check()
{
    if (!m_in) return;
    const bool server = !m_server->text().trimmed().isEmpty(), name = !m_name->text().trimmed().isEmpty();
    jellyparts::may(m_in, m_busy ? q("Asking Jellyfin…") : !server ? q("Type the server's address first.") : !name ? q("Type your Jellyfin user name first.") : QString());
    jellyparts::may(m_quick, m_busy ? q("Asking Jellyfin…") : !server ? q("Type the server's address first.") : QString(), q("Six digits, typed on a device where you are signed in, instead of the password."));
}

void JellySignIn::busy(bool on, const QString& text)
{
    m_busy = on;
    if (!on) m_waits = false;
    if (!m_in) return;
    for (QLineEdit* e : {m_server, m_name, m_password}) e->setEnabled(!on);
    m_form->setVisible(!m_waits);
    m_waiting->setVisible(m_waits);
    say(text, {});
    check();
}

void JellySignIn::say(const QString& text, const QString& t)
{
    if (!m_said) return;
    m_said->setText(text);
    m_said->setObjectName(t.isEmpty() ? q("muted") : QString());
    m_said->setProperty("tone", QVariant());
    tone(m_said, t);
    m_said->style()->unpolish(m_said);
    m_said->style()->polish(m_said);
    m_said->setVisible(!text.isEmpty());
}

QString JellySignIn::told() const { return m_said ? m_said->text() : QString(); }
QString JellySignIn::lookResult() const { return m_result ? m_result->text() : QString(); }
QString JellySignIn::codeShown() const { return m_code && m_waits ? m_code->text() : QString(); }

void JellySignIn::press(bool quick)
{
    if (!m_in || m_busy) return;
    if (!quick && !m_in->isEnabled()) {
        say(m_in->toolTip(), q("err"));
        return askName(false);
    }
    const auto done = [self = QPointer<JellySignIn>(this)](bool ok, const QString& why) {
        if (!self) return;
        self->busy(false);
        if (!ok) {
            self->say(why, q("err"));
            if (why == P::wrongPassword()) {                      // that is what is typed again
                self->m_password->setFocus();
                self->m_password->selectAll();
            } else if (why.contains(q("address"))) {
                fixes::focus(self->m_server);
            } else if (why.contains(q("user name"))) {
                fixes::focus(self->m_name);
            }
            return;
        }
        self->m_password->clear();
        emit self->settingsChanged();
    };
    busy(true, q("Asking Jellyfin…"));
    if (!quick) return m_c.signIn(m_server->text(), m_name->text(), m_password->text(), m_stay->isChecked(), done);
    m_c.quickConnect(m_server->text(), m_stay->isChecked(), [self = QPointer<JellySignIn>(this)](const QString& code) {
        if (!self) return;
        self->m_waits = true;
        self->m_code->setText(code);
        self->busy(true);
        self->m_cancel->setFocus();
    }, done);
}

void JellySignIn::fill(const QString& server, const QString& name, const QString& password)
{
    if (!m_server) return;
    m_server->setText(server);
    m_name->setText(name);
    m_password->setText(password);
    showFound();
}

void JellySignIn::opened()
{
    if (m_looked) return;
    m_looked = true;
    m_c.look(false);
}

// ---------------------------------------------------------------------------------------------------------------
// The page

JellyfinPage::JellyfinPage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_c(new JellyfinClient(s, this)), m_do(new JellyActions(*m_c, s, this))
{
    setProperty("thin", true);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_typed.setSingleShot(true);
    m_typed.setInterval(450);

    auto* whole = new QVBoxLayout(this);                          // over all of it: the row that some places have at the bottom
    whole->setContentsMargins(0, 0, 0, 0);
    whole->setSpacing(0);
    auto* v = new QVBoxLayout;
    gaps::page(v);
    whole->addLayout(v, 1);

    m_top = new QFrame;
    m_top->setObjectName(q("card"));
    auto* h = new QHBoxLayout(m_top);
    h->setContentsMargins(14, 9, 10, 9);
    h->setSpacing(8);
    m_dot = new QLabel(q("●"));
    m_name = label({}, "value", false);
    m_about = label({}, "muted");
    m_about->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_restart = new QPushButton(q("Restart Needed"));
    m_restart->setObjectName(q("pill"));
    m_restart->setToolTip(q("Something was changed that takes effect after a restart. A click restarts Jellyfin; it asks first."));
    m_restart->setCursor(Qt::PointingHandCursor);
    m_restart->hide();
    connect(m_restart, &QPushButton::clicked, this, &JellyfinPage::askRestart);
    m_now = new QPushButton(q("Try Again"));
    m_now->setFocusPolicy(Qt::TabFocus);                          // (greyed for a moment, it would hand the caret to the search)
    m_now->hide();
    connect(m_now, &QPushButton::clicked, this, [this] {
        m_now->setText(q("Trying…"));                             // for a moment at least: a refusal comes at once
        m_now->setEnabled(false);
        m_c->get(q("/System/Info/Public"), {}, [self = QPointer<JellyfinPage>(this)](const P::Answer& a) {
            QTimer::singleShot(500, self, [self, a] {
                self->m_now->setText(q("Try Again"));
                self->m_now->setEnabled(true);
                if (a.ok()) self->look();
            });
        });
    });
    m_search = new QLineEdit;
    m_search->setPlaceholderText(q("Search Media"));
    m_search->setAccessibleName(q("Search Media"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(130);
    m_search->setMaximumWidth(230);
    m_browser = new QPushButton(q("Open in Browser"));
    m_browser->setToolTip(q("Jellyfin's own web page."));
    m_customize = new QPushButton(q("Customize"));
    m_customize->setToolTip(q("Choose which cards there are, and move and size them."));
    h->addWidget(m_dot);
    h->addWidget(m_name);
    h->addWidget(m_about, 1);
    h->addWidget(m_now);
    h->addWidget(m_restart);
    h->addWidget(m_search, 1);
    h->addWidget(m_browser);
    h->addWidget(m_customize);
    m_more = menus::moreButton(h, [this] { return moreMenu(); });
    m_top->setMinimumHeight(2 * m_about->fontMetrics().lineSpacing() + 18);      // two lines of a problem fit in: the page stays where it is
    v->addWidget(m_top);
    LineUp::with(this, {m_top});

    m_stack = new QStackedWidget;
    v->addWidget(m_stack, 1);
    m_signIn = new JellySignIn(*m_c, s);
    m_stack->addWidget(m_signIn);

    m_body = new QWidget;
    auto* b = new QVBoxLayout(m_body);
    b->setContentsMargins(0, 0, 0, 0);
    m_split = new QSplitter(Qt::Horizontal);
    m_split->setObjectName(q("jellySplit"));
    m_split->setHandleWidth(gaps::kCards);
    m_split->setChildrenCollapsible(false);
    b->addWidget(m_split);
    m_side = new QFrame;
    m_side->setObjectName(q("card"));
    m_side->setMinimumWidth(kMenuLeast);
    m_side->setMaximumWidth(kMenuMost);
    m_places = new QStackedWidget;
    // Over the page of a movie, a show ...: the way back, and where it is.
    auto* column = new QWidget;
    auto* cv = new QVBoxLayout(column);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(8);
    m_path = new QWidget;
    m_crumbs = new QHBoxLayout(m_path);
    m_crumbs->setContentsMargins(0, 0, 0, 0);
    m_crumbs->setSpacing(2);
    m_back = new QToolButton;
    m_back->setObjectName(q("crumb"));
    m_back->setText(q("Back"));
    m_back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_back->setIconSize(QSize(16, 16));
    m_back->setCursor(Qt::PointingHandCursor);
    m_back->setToolTip(q("Back to where you came from (Alt+Left, Backspace or Escape)."));
    connect(m_back, &QToolButton::clicked, this, &JellyfinPage::back);
    m_crumbs->addWidget(m_back);
    m_crumbs->addSpacing(10);
    m_crumbs->addStretch(1);
    m_path->hide();
    cv->addWidget(m_path);
    cv->addWidget(m_places, 1);
    m_split->addWidget(m_side);
    m_split->addWidget(column);
    m_split->setStretchFactor(0, 0);
    m_split->setStretchFactor(1, 1);
    m_sides = new SidePanels(s, q("jellyfin_menu"), this);
    m_sides->locksShown = true;
    auto* sv = new QVBoxLayout(m_side);
    sv->setContentsMargins(7, 3, 1, 8);
    sv->setSpacing(0);
    auto* sh = new QHBoxLayout;
    sh->setContentsMargins(0, 0, 6, 0);
    sh->addWidget(m_sides->add(q("menu"), q("the menu"), m_side, m_split));
    sv->addLayout(sh);
    m_list = new QListWidget;
    m_list->setObjectName(q("jellyMenu"));
    m_list->setAccessibleName(q("Jellyfin's places"));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setIconSize(QSize(16, 16));
    m_list->setMouseTracking(true);
    auto* sl = new QHBoxLayout;                                   // its scroll bar lies in the margin: no name is cut because of it
    sl->setContentsMargins(0, 0, 6, 0);
    sl->addWidget(m_list);
    sv->addLayout(sl, 1);
    connect(m_list->verticalScrollBar(), &QScrollBar::rangeChanged, this, [sl](int least, int most) { sl->setContentsMargins(0, 0, most > least ? 1 : 6, 0); });
    m_sides->start();
    m_stack->addWidget(m_body);

    m_notice = new QWidget;
    auto* n = new QVBoxLayout(m_notice);
    n->setSpacing(14);
    n->addStretch(2);
    m_noticeText = label({}, "emptyText");
    m_noticeText->setAlignment(Qt::AlignCenter);
    m_noticeText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    n->addWidget(m_noticeText);
    auto* nr = new QHBoxLayout;
    nr->addStretch(1);
    m_again = new QPushButton(q("Try Again"));
    m_again->setObjectName(q("primary"));
    m_elsewhere = new QPushButton(q("Sign In Somewhere Else"));
    nr->addWidget(m_again);
    nr->addWidget(m_elsewhere);
    nr->addStretch(1);
    n->addLayout(nr);
    n->addStretch(3);
    m_stack->addWidget(m_notice);

    connect(m_again, &QPushButton::clicked, this, &JellyfinPage::look);
    connect(m_elsewhere, &QPushButton::clicked, this, &JellyfinPage::signOut);
    connect(m_browser, &QPushButton::clicked, this, [this] { m_do->browse(QUrl(m_c->pageAddress())); });
    connect(m_customize, &QPushButton::clicked, this, [this] {
        if (JellyPlace* p = shown()) p->board()->setCustomizing(!p->board()->customizing());
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) { if (i) go(i->data(Qt::UserRole).toString()); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) { if (i && !m_stays) go(i->data(Qt::UserRole).toString()); });   // back to it from one of its movies
    connect(m_split, &QSplitter::splitterMoved, this, &JellyfinPage::keepWidth);
    connect(m_sides, &SidePanels::changed, this, &JellyfinPage::saveSettingsSoon);
    const auto search = [this] {
        m_typed.stop();
        const QString t = m_search->text().trimmed();
        if (!t.isEmpty()) return go(q("search/") + t);
        if (place().startsWith(QLatin1String("search/"))) back();
    };
    connect(m_search, &QLineEdit::textEdited, this, [this] { m_typed.start(); });
    connect(&m_typed, &QTimer::timeout, this, search);
    connect(m_search, &QLineEdit::returnPressed, this, search);
    m_search->installEventFilter(this);

    connect(m_signIn, &JellySignIn::settingsChanged, this, &JellyfinPage::saveSettingsSoon);
    connect(m_do, &JellyActions::said, this, &JellyfinPage::say);
    connect(m_do, &JellyActions::openWanted, this, &JellyfinPage::open);
    connect(m_do, &JellyActions::detailsWanted, this, &JellyfinPage::openDetails);
    connect(m_do, &JellyActions::fileWanted, this, &JellyfinPage::fileWanted);
    connect(m_do, &JellyActions::playHere, this, &JellyfinPage::playHere);
    connect(m_do, &JellyActions::leftHere, this, [this](bool gone) {
        if (!m_player || !m_player->film()) return;
        if (gone) m_player->close();
        else if (!m_player->paused()) m_player->toggle();
    });
    connect(m_do, &JellyActions::defaultWanted, this, [this] { emit settingsWanted(SettingsDialog::PlayingPage); });
    m_do->whyNotHere = [this] {
        QString why;
        return PlayerLibrary::canFetch() || player().library().ready(&why) ? QString() : why;
    };
    connect(m_do, &JellyActions::changed, this, [this](const Item& i) {
        for (JellyPlace* p : std::as_const(m_made))
            if (auto* m = qobject_cast<MediaPlace*>(p)) m->itemChanged(i);
    });
    connect(m_do, &JellyActions::renewed, this, [this](const QString& id) {
        for (JellyPlace* p : std::as_const(m_made))
            if (auto* m = qobject_cast<MediaPlace*>(p)) m->renewed(id);
    });
    connect(m_do, &JellyActions::undoable, this, [this](const QString& text, const QString& what, std::function<void()> undo) {
        m_undo = std::move(undo);
        m_undoWhat = what;
        tell(text, q("ok"), q("Undo"), [this] {
            if (m_undo) std::exchange(m_undo, {})();
        });
    });
    connect(m_do, &JellyActions::setGone, this, &JellyfinPage::setGone);
    connect(m_do, &JellyActions::setsChanged, this, [this] {
        if (auto* l = qobject_cast<LibraryPlace*>(m_made.value(q("library")))) l->setsChanged();
        if (auto* p = qobject_cast<MediaPlace*>(shown()); p && !qobject_cast<LibraryPlace*>(p)) p->look();
        // (the first collection of all: Jellyfin makes the library for them with it)
        if (std::none_of(m_c->views().begin(), m_c->views().end(), [](const Item& v) { return v.collection == QLatin1String("boxsets"); })) m_c->load(P::Views);
    });
    connect(m_c, &P::stateChanged, this, [this] {
        if (m_c->state() == P::SignedOut) signedOut();
        if (m_c->state() == P::Ready) {
            m_c->load(P::Views);
            if (JellyPlace* p = shown()) p->look();               // back again: everything may have changed
            if (goChanged) askGoFilms(0);
        }
        showState();
    });
    connect(m_c, &P::changed, this, [this](int part) {
        if (part == P::Views) showState();
        else if (part == P::Info) {
            showHead();
            showMenu();
            emit statusChanged();                                 // the server's name
        }
    });
    for (const Qt::Key key : {Qt::Key_Escape, Qt::Key_Backspace}) {
        auto* s = new QShortcut(QKeySequence(key), m_body, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
        s->setEnabled(false);                                     // only while the way back is shown
        connect(s, &QShortcut::activated, this, &JellyfinPage::back);
        m_backKeys << s;
    }

    m_menu = new QMenu(q("&Jellyfin"), this);
    m_menu->addAction(q("&Refresh"), this, &JellyfinPage::look)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(q("&Back"), this, &JellyfinPage::back)->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    m_menu->addAction(q("&Forward"), this, &JellyfinPage::forward)->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    m_menu->addAction(q("&Home"), this, [this] { if (shown()) go(q("home")); });
    m_menu->addAction(q("Its &Dashboard"), this, [this] { if (shown() && m_c->isAdmin()) go(q("dashboard")); });
    m_menu->addSeparator();
    m_menu->addAction(q("&Open in Browser"), this, [this] { if (m_c->isSignedIn()) m_browser->click(); });
    m_menu->addAction(q("C&ustomize Cards"), this, [this] { if (shown()) m_customize->click(); });
    m_menu->addSeparator();
    m_menu->addAction(q("&Scan All Libraries"), this, &JellyfinPage::scanAll);
    m_menu->addSeparator();
    m_menu->addAction(q("Sign Ou&t"), this, &JellyfinPage::signOut);
    m_menu->addSeparator();
    QAction* save = m_menu->addAction(q("Sa&ve Pictures and Details"), this, &JellyfinPage::saveDetails);
    save->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_S));
    QAction* undo = m_menu->addAction(q("&Undo"), this, &JellyfinPage::undoLast);
    undo->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z));
    undo->setProperty("undo", true);                              // (Edit > Undo is this one)
    connect(m_menu, &QMenu::aboutToShow, this, [this, save, undo] {
        const auto* d = qobject_cast<const DetailsPlace*>(shown());
        menus::setAvailable(save, d && d->saveButton()->isEnabled(), d ? d->saveButton()->toolTip() : q("It saves what was changed on the page Pictures and Details."));
        QString no;
        const QString what = undoWhat(&no);
        undo->setText(what.isEmpty() ? q("&Undo") : QStringLiteral("&Undo %1").arg(QString(what).replace(QLatin1Char('&'), QLatin1String("&&"))));
        menus::setAvailable(undo, no.isEmpty(), no);
        const QList<QAction*> a = m_menu->actions();
        const JellyPlace* p = shown();
        const QString in = q("Sign in first.");
        menus::setAvailable(a.at(0), m_c->isSignedIn(), in);
        menus::setAvailable(a.at(2), canGoBack(), q("This is where you began."));
        menus::setAvailable(a.at(3), canGoForward(), q("There is nothing to go forward to."));
        menus::setAvailable(a.at(4), p, in);
        menus::setAvailable(a.at(5), p && m_c->isAdmin(), p ? q("Only administrators can open it.") : in);
        menus::setAvailable(a.at(7), m_c->isSignedIn(), in);
        menus::setAvailable(a.at(8), p, in);
        a.at(8)->setText(p && p->board()->customizing() ? q("Done C&ustomizing") : q("C&ustomize Cards"));
        menus::setAvailable(a.at(10), m_c->state() == P::Ready && m_c->isAdmin(), m_c->state() == P::Ready ? q("Only administrators can do that.") : in);
        menus::setAvailable(a.at(12), m_c->isSignedIn(), q("Nobody is signed in."));
    });
    menus::releaseOnHide(m_menu);

    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (m_c->state() == P::Ready)
            if (JellyPlace* p = shown()) p->tick();
    });
    qApp->installEventFilter(this);                               // the mouse's Back and Forward buttons
    showState();
}

JellyfinPage::~JellyfinPage()
{
    qApp->removeEventFilter(this);
    // Its places ask through the client: they go first.
    for (JellyPlace* p : std::as_const(m_made)) p->disconnect(this);
    m_c->disconnect();
}

// ---------------------------------------------------------------------------------------------------------------
// Where to

JellyPlace* JellyfinPage::made(const QString& kind)
{
    if (JellyPlace* p = m_made.value(kind)) return p;
    JellyPlace* p = nullptr;
    if (kind == QLatin1String("home")) p = new HomePlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("library")) p = new LibraryPlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("favorites")) p = new FavoritesPlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("search")) p = new SearchPlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("title")) p = new TitlePlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("episode")) p = new EpisodePlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("show")) p = new ShowPlace(*m_c, m_s, *m_do);
    else if (kind == QLatin1String("set") || kind == QLatin1String("person")) p = new SetPlace(*m_c, m_s, *m_do, kind == QLatin1String("person"));
    else if (kind == QLatin1String("player")) p = new PlayerPlace(*m_c, m_s, *m_do, player());
    else if (kind == QLatin1String("details")) p = new DetailsPlace(*m_c, m_s, *m_do);
    else p = jellyadmin::make(kind, *m_c, m_s, *m_do);
    if (!p) return nullptr;
    p->setProperty("kind", kind);
    m_made.insert(kind, p);
    m_places->addWidget(p);
    connect(p, &JellyPlace::settingsChanged, this, &JellyfinPage::saveSettingsSoon);
    connect(p, &JellyPlace::said, this, &JellyfinPage::say);
    connect(p, &JellyPlace::placeWanted, this, &JellyfinPage::go);
    connect(p->board(), &Dashboard::customizingChanged, this, &JellyfinPage::showHead);
    if (kind == QLatin1String("details")) connect(p, &JellyPlace::titleChanged, this, &JellyfinPage::showPath);
    return p;
}

QString JellyfinPage::place() const { return m_at >= 0 ? m_way.at(m_at).place : QString(); }

JellyPlace* JellyfinPage::shown() const { return m_stack->currentWidget() == m_body ? qobject_cast<JellyPlace*>(m_places->currentWidget()) : nullptr; }

void JellyfinPage::go(const QString& place)
{
    if (place.isEmpty() || place == this->place()) return;
    to({place, {}});
}

void JellyfinPage::open(const Item& i)
{
    if (i.id.isEmpty()) return;
    if (!i.type.isEmpty()) return routed(i);
    // Only its id is known (a line of the activity).
    m_c->get(q("/Items/") + i.id, {{q("userId"), m_c->userId()}}, [self = QPointer<JellyfinPage>(this)](const P::Answer& a) {
        if (!self) return;
        const Item whole = parseItem(a.json().object());
        if (!a.ok() || whole.id.isEmpty()) return self->say(a.status == 404 || a.ok() ? q("It isn't in Jellyfin any more.") : a.error, true);
        self->routed(whole);
    });
}

void JellyfinPage::openDetails(const Item& i)
{
    if (i.id.isEmpty() || !m_do->whyNotEdit().isEmpty()) return;
    if (m_at >= 0 && m_way.at(m_at).place == QLatin1String("details") && m_way.at(m_at).item.id == i.id) return;
    to({q("details"), i});
}

bool JellyfinPage::mayLeave()
{
    auto* d = qobject_cast<DetailsPlace*>(m_places->currentWidget());
    if (!d || !shown() || !d->isBusy()) return true;
    if (d->isSaving()) {
        say(q("Wait until it is saved: that takes a moment."), true);
        return false;
    }
    if (!asks::sure(this, {QStringLiteral("Leave %1 without saving?").arg(details::nameOf(d->item())), d->changes(), q("Leave Without Saving"), true, q("Pictures and Details")})) return false;
    d->drop();
    return true;
}

void JellyfinPage::saveDetails()
{
    auto* d = qobject_cast<DetailsPlace*>(shown());
    if (!d) return;
    if (d->saveButton()->isEnabled()) return d->save();
    if (!d->isSaving()) say(d->saveButton()->toolTip(), true);
}

QString JellyfinPage::undoWhat(QString* whyNot) const
{
    const auto* d = qobject_cast<const DetailsPlace*>(shown());
    if (d && d->undoButton()->isEnabled()) return d->hasChanges() ? q("What Was Changed Here") : q("the Last Save");
    if (m_undo) return m_undoWhat;
    if (whyNot) *whyNot = d ? d->undoButton()->toolTip() : q("There is nothing to undo on this page.");
    return {};
}

void JellyfinPage::undoLast()
{
    auto* d = qobject_cast<DetailsPlace*>(shown());
    if (d && d->undoButton()->isEnabled()) return d->undo();
    if (!m_undo) return;
    untell();
    std::exchange(m_undo, {})();
}

void JellyfinPage::setGone(const QString& id)
{
    bool here = false;
    for (int k = int(m_way.size()) - 1; k >= 0; --k) {
        if (plainId(m_way.at(k).item.id) != plainId(id)) continue;
        here = here || k == m_at;
        m_way.removeAt(k);
        if (k <= m_at) --m_at;
    }
    if (!here) return showPath();
    if (m_at < 0) go(q("home"));
    else showStop();
}

Item JellyfinPage::openTitle() const
{
    const QString at = place();
    if (at != QLatin1String("item") && at != QLatin1String("player") && at != QLatin1String("details")) return {};
    const auto* now = qobject_cast<const ItemPlace*>(m_places->currentWidget());
    const auto* changing = qobject_cast<const DetailsPlace*>(m_places->currentWidget());
    return now && !now->item().id.isEmpty() ? now->item() : changing && !changing->item().id.isEmpty() ? changing->item() : m_way.at(m_at).item;
}

void JellyfinPage::chooseLibrary()
{
    const QSignalBlocker quiet(m_list);
    for (int k = m_at; k >= 0; --k) {
        const QString from = m_way.at(k).place;
        if (from == QLatin1String("item") || from == QLatin1String("player") || from == QLatin1String("details")) continue;
        QListWidgetItem* chosen = nullptr;
        const QString at = from.startsWith(QLatin1String("library/")) ? from.section(QLatin1Char('/'), 0, 1) : from;
        for (int i = 0; i < m_list->count() && !chosen; ++i)
            if (m_list->item(i)->data(Qt::UserRole).toString() == at) chosen = m_list->item(i);
        return chosen ? m_list->setCurrentItem(chosen, QItemSelectionModel::ClearAndSelect) : m_list->setCurrentItem(nullptr);
    }
}

void JellyfinPage::routed(const Item& i)
{
    if (m_at >= 0 && m_way.at(m_at).place == QLatin1String("item") && m_way.at(m_at).item.id == i.id) return;
    to({q("item"), i});
}

void JellyfinPage::to(const Stop& s)
{
    if (!mayLeave()) {                                            // (what was clicked in the menu or typed isn't where one is)
        m_typed.stop();
        m_search->clear();
        // (later: the menu is still busy with the click, and would mark what was clicked after this. The rest of that click doesn't ask again.)
        m_stays = true;
        return QTimer::singleShot(0, this, [this] {
            m_stays = false;
            chooseLibrary();
        });
    }
    const bool typing = s.place.startsWith(QLatin1String("search/")) && place().startsWith(QLatin1String("search/"));
    m_way.resize(m_at + 1);
    if (typing) m_way.last() = s;                                 // the next letter isn't a stop of its own
    else m_way << s;
    if (m_way.size() > 100) m_way.removeFirst();
    m_at = int(m_way.size()) - 1;
    showStop();
}

void JellyfinPage::back()
{
    if (!canGoBack() || !mayLeave()) return;
    --m_at;
    showStop();
}

void JellyfinPage::forward()
{
    if (!canGoForward() || !mayLeave()) return;
    ++m_at;
    showStop();
}

void JellyfinPage::showStop()
{
    if (m_at < 0 || m_stack->currentWidget() != m_body) return;
    const Stop s = m_way.at(m_at);
    const QString kind = s.place == QLatin1String("item") ? placeOf(s.item.type) : s.place.section(QLatin1Char('/'), 0, 0), rest = s.place.section(QLatin1Char('/'), 1);
    QString at = s.place;                                         // what the menu and the settings call it
    const QWidget* was = m_places->currentWidget();               // (asked first: the first one made is the current one by itself)
    const bool over = kind == QLatin1String("player") && (!player().film() || player().film()->page() != key());
    JellyPlace* p = over ? nullptr : made(kind);
    if (!p) {                                                     // one that there is no more, or a film that was closed
        m_way.removeAt(m_at--);
        if (m_at < 0) go(q("home"));
        else if (over) showStop();
        return;
    }
    if (JellyPlace* last = shown(); last && last != p) last->board()->setCustomizing(false);
    const bool other = was != p;
    m_places->setCurrentWidget(p);
    if (kind == QLatin1String("library")) {
        Item view = s.item;
        const QString id = rest.section(QLatin1Char('/'), 0, 0);  // ("<id>/new": what was added last at the top)
        if (s.place != QLatin1String("item")) {
            at = kind + QLatin1Char('/') + id;
            for (const Item& v : m_c->views())
                if (plainId(v.id) == plainId(id)) view = v;
            const auto gone = [this, &id] { return std::none_of(m_c->libraries().begin(), m_c->libraries().end(), [&id](const Library& l) { return plainId(l.id) == plainId(id); }); };
            if (view.id.isEmpty() && m_c->has(P::Libraries) && gone()) {     // removed or renamed since: there is no such library any more
                m_way.removeAt(m_at--);
                if (m_at < 0) go(q("home"));
                else showStop();
                return;
            }
            if (view.id.isEmpty()) {                              // one that this user doesn't see on Home
                view.id = id;
                view.type = q("CollectionFolder");
                view.folder = true;
                for (const Library& l : m_c->libraries()) {
                    if (plainId(l.id) != plainId(id)) continue;
                    view.name = l.name;
                    view.collection = l.kind;
                }
            }
        }
        static_cast<LibraryPlace*>(p)->openLibrary(view, s.place != QLatin1String("item") && rest.endsWith(QLatin1String("/new")));
    } else if (kind == QLatin1String("search")) {
        p->open(rest);
    } else if (kind == QLatin1String("show") && s.item.type == QLatin1String("Season")) {
        auto* show = static_cast<ShowPlace*>(p);
        if (show->item().id != s.item.seriesId) {
            Item series;
            series.id = s.item.seriesId;
            series.type = q("Series");
            series.name = s.item.series;
            show->showItem(series);
        }
        show->chooseSeason(s.item.id);
    } else if (kind == QLatin1String("details")) {
        static_cast<DetailsPlace*>(p)->showItem(s.item);
    } else if (s.place == QLatin1String("item")) {
        auto* one = static_cast<ItemPlace*>(p);
        if (one->item().id != s.item.id) one->showItem(s.item);
        else if (other) one->look();
    } else {
        p->refill();
        if (other || !m_c->isLoading()) p->look();
        if (!rest.isEmpty()) {                                    // one of its rows, or something to do there: once
            at = kind;
            m_way[m_at].place = kind;
            p->open(rest);
        }
    }
    if (const QString keep = s.place == QLatin1String("item") || kind == QLatin1String("search") || kind == QLatin1String("player") || kind == QLatin1String("details") ? QString() : at; !keep.isEmpty() && keep != m_s.jellyfinPlace) {
        m_s.jellyfinPlace = keep;
        saveSettingsSoon();
    }
    {
        const QSignalBlocker quiet(m_list);
        QListWidgetItem* chosen = nullptr;
        for (int i = 0; i < m_list->count() && !chosen; ++i)
            if (m_list->item(i)->data(Qt::UserRole).toString() == at) chosen = m_list->item(i);
        // A movie's page: the library it was opened from stays chosen.
        if (chosen || kind == QLatin1String("search")) m_list->setCurrentItem(chosen);
        if (chosen) m_list->scrollToItem(chosen);
    }
    if (kind == QLatin1String("search")) {
        if (m_search->text().trimmed() != rest) m_search->setText(rest);
    } else if (!m_search->hasFocus() || !m_typed.isActive()) {
        m_search->clear();
    }
    showHead();
    showFoot();
    showPath();
}

// "Back   TV Shows › Early Films › A Trip to the Moon": where a movie's or a show's page is, and the way back from it.
void JellyfinPage::showPath()
{
    const bool details = m_at >= 0 && m_way.at(m_at).place == QLatin1String("details");
    const bool item = details || (m_at >= 0 && (m_way.at(m_at).place == QLatin1String("item") || m_way.at(m_at).place == QLatin1String("player")));
    m_path->setVisible(item);
    for (QShortcut* s : std::as_const(m_backKeys)) s->setEnabled(item && canGoBack());
    if (!item) return;
    const QColor ink = palette().color(QPalette::WindowText);
    m_back->setIcon(icons::icon(q("back"), ink, 16));
    m_back->setEnabled(canGoBack());
    while (m_crumbs->count() > 3) {                               // (Back, the gap after it and the stretch at the end stay)
        QLayoutItem* old = m_crumbs->takeAt(2);
        if (QWidget* w = old->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete old;
    }
    const auto put = [this](QWidget* w) { m_crumbs->insertWidget(m_crumbs->count() - 1, w); };
    const auto crumb = [&](const QString& name, std::function<void()> run) {
        if (m_crumbs->count() > 3) put(label(q("›"), "muted", false));
        auto* b = new QToolButton;
        b->setObjectName(q("crumb"));
        b->setProperty("current", !run);
        b->ensurePolished();
        const QString text = b->fontMetrics().elidedText(name, Qt::ElideRight, 340);
        b->setText(QString(text).replace(QLatin1Char('&'), QLatin1String("&&")));
        if (text != name) b->setToolTip(name);
        if (run) {
            b->setCursor(Qt::PointingHandCursor);
            connect(b, &QToolButton::clicked, this, run);
        } else {
            b->setAttribute(Qt::WA_TransparentForMouseEvents);
            b->setFocusPolicy(Qt::NoFocus);
        }
        put(b);
    };
    // The last place that isn't a title: a library, a search, Home ...
    for (int k = m_at - 1; k >= 0; --k) {
        const QString from = m_way.at(k).place;
        if (from == QLatin1String("item") || from == QLatin1String("player") || from == QLatin1String("details")) continue;
        QString name = from.startsWith(QLatin1String("search/")) ? QStringLiteral("“%1”").arg(from.section(QLatin1Char('/'), 1)) : QString();
        const QString entry = from.endsWith(QLatin1String("/new")) ? from.chopped(4) : from;
        for (int i = 0; i < m_list->count() && name.isEmpty(); ++i)
            if (m_list->item(i)->data(Qt::UserRole).toString() == entry) name = m_list->item(i)->text();
        if (!name.isEmpty()) crumb(name, [this, from] { go(from); });
        break;
    }
    const Item i = openTitle();
    if ((i.type == QLatin1String("Episode") || (details && i.type == QLatin1String("Season"))) && !i.series.isEmpty() && !i.seriesId.isEmpty())
        crumb(i.series, [this, i] {
            Item show;
            show.id = i.seriesId;
            show.type = q("Series");
            show.name = i.series;
            open(show);
        });
    if (details) crumb(i.year > 0 && i.type != QLatin1String("Episode") ? QStringLiteral("%1 (%2)").arg(i.name).arg(i.year) : i.name, [this, i] {
        // Its own page: the one that this was opened from, if it was.
        if (m_at > 0 && m_way.at(m_at - 1).place == QLatin1String("item") && m_way.at(m_at - 1).item.id == i.id) back();
        else open(i);
    });
    crumb(details ? q("Pictures and Details") : i.name, {});
}

// ---------------------------------------------------------------------------------------------------------------
// The film that plays

void JellyfinPage::setPlayer(Player* p)
{
    if (m_player) disconnect(m_player, nullptr, this, nullptr);
    m_player = p;
    if (!p) return;
    connect(p, &Player::filmChanged, this, &JellyfinPage::filmChanged);
    connect(p, &Player::settingsChanged, this, &JellyfinPage::saveSettingsSoon);
}

Player& JellyfinPage::player()
{
    if (!m_player) setPlayer(new Player(m_s, this));
    return *m_player;
}

void JellyfinPage::playHere(const QList<Item>& items, double at)
{
    if (items.isEmpty()) return;
    // The one that plays already, in the corner: back to it. ("From the Start" is meant: at is 0 although it was left later)
    if ((at > 0 || items.first().at <= 0) && player().goOn(key(), items.first().id)) return;
    player().open(new JellyFilm(*m_c, *m_do, items, at), at);
    player().goBack();                                            // (the window comes to this page, wherever it was)
    if (place() != QLatin1String("player")) showFilm();
}

void JellyfinPage::showFilm()
{
    if (!m_player || !m_player->film() || m_player->film()->page() != key()) return;
    const Item now = static_cast<JellyFilm*>(m_player->film())->item();
    if (place() != QLatin1String("player")) return to({q("player"), now});
    m_way[m_at].item = now;
    showPath();
}

void JellyfinPage::filmChanged()
{
    if (place() != QLatin1String("player")) return;
    if (m_player && m_player->film() && m_player->film()->page() == key()) return showFilm();
    if (canGoBack()) back();                                      // closed: there is nothing to see here any more
    else showStop();
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void JellyfinPage::showState()
{
    const P::State state = m_c->state();
    const bool views = m_c->has(P::Views);
    QWidget* w = state == P::SignedOut ? static_cast<QWidget*>(m_signIn) : views ? m_body : m_notice;
    m_top->setVisible(state != P::SignedOut);
    if (w == m_notice) {
        const QString why = m_c->isRestarting() ? QString() : state == P::Away ? m_c->problem() : m_c->problemOf(P::Views);
        m_noticeText->setText(m_c->isRestarting() ? q("Jellyfin is restarting…") : why.isEmpty() ? q("Asking Jellyfin…") : why + (state == P::Away ? q("\n\nPackrat tries again automatically.") : QString()));
        m_again->setVisible(!why.isEmpty());
        m_elsewhere->setVisible(!why.isEmpty());
    }
    m_stack->setCurrentWidget(w);
    if (state == P::SignedOut && isVisible()) m_signIn->opened();
    if (w == m_body) {
        const QString now = HomePlace::libraries(m_c->views());
        if (now != m_homeOf) {                                    // Home has a card for each library
            m_homeOf = now;
            if (JellyPlace* old = m_made.take(q("home"))) {
                m_places->removeWidget(old);
                old->disconnect(this);                            // (only from here: signedOut() says why)
                old->deleteLater();
            }
        }
        showMenu();
        // (until it is sized by hand, a library's longer name makes it a little wider)
        int longest = 0;
        for (int i = 0; i < m_list->count(); ++i) longest = qMax(longest, m_list->fontMetrics().horizontalAdvance(m_list->item(i)->text()));
        const int usual = qBound(kMenuWidth, longest + 66, 220);
        const int width = qBound(kMenuLeast, m_s.panelWidth(q("jellyfin_menu"), usual), kMenuMost);
        const bool right = m_sides->onRight(q("menu"));
        if (m_side->width() != width && !m_split->property("sized").toBool()) {
            m_split->setProperty("sized", true);
            const int rest = qMax(200, m_split->width() - width - m_split->handleWidth());
            m_split->setSizes(right ? QList<int>{rest, width} : QList<int>{width, rest});
        }
        if (m_at < 0) {
            const QString kept = m_s.jellyfinPlace;
            bool admin = false, known = kept == QLatin1String("home") || kept == QLatin1String("favorites");
            for (const jellyadmin::Entry& e : jellyadmin::entries()) admin = admin || e.id == kept;
            for (const Item& v : m_c->views()) known = known || kept == q("library/") + v.id;
            go(known || (admin && m_c->isAdmin()) ? kept : q("home"));
        } else if (!shown() || !m_made.contains(m_places->currentWidget()->property("kind").toString())) {
            showStop();
        }
    }
    showFoot();
    showHead();
    emit statusChanged();
}

void JellyfinPage::showFoot()
{
    QFrame* f = shown() ? shown()->foot() : nullptr;
    if (m_foot && m_foot != f) m_foot->hide();
    m_foot = f;
    if (!f) return;
    if (f->parentWidget() != this) static_cast<QVBoxLayout*>(layout())->addWidget(f);
    f->show();
}

void JellyfinPage::showHead()
{
    const P::State state = m_c->state();
    const Info& i = m_c->info();
    const bool restarting = m_c->isRestarting(), away = state == P::Away && !restarting;
    tone(m_dot, state == P::Ready && !restarting ? q("ok") : q("warn"));
    m_name->setText(i.name.isEmpty() ? QUrl(m_c->address()).host() : i.name);
    m_name->setToolTip(m_c->address());
    const bool warns = restarting || away, restart = i.restartNeeded && m_c->isAdmin() && !warns;
    // (beside Restart Needed there is less room in a small window: the version is in the tooltip then)
    const QString version = restart || i.version.isEmpty() ? QString() : QStringLiteral("Jellyfin %1").arg(shortVersion(i.version));
    const QString in = m_c->user().isEmpty() ? QString() : (version.isEmpty() ? QStringLiteral("Signed in as %1") : QStringLiteral("signed in as %1")).arg(m_c->user());
    m_about->setText(restarting ? q("Jellyfin is restarting. That takes about a minute.") : away ? QStringLiteral("%1 Packrat tries again automatically.").arg(m_c->problem())
                     : version.isEmpty() ? in : QStringList{version, in}.join(q(", ")));
    m_about->setToolTip(i.version.isEmpty() ? QString() : QStringLiteral("Jellyfin %1").arg(i.version));
    if (m_about->objectName() != (warns ? QString() : q("muted"))) {
        m_about->setObjectName(warns ? QString() : q("muted"));
        m_about->setProperty("tone", warns ? q("warn") : QString());
        m_about->style()->unpolish(m_about);
        m_about->style()->polish(m_about);
    }
    m_now->setVisible(away);
    m_restart->setVisible(restart);
    const JellyPlace* p = shown();
    const bool on = p && p->board()->customizing();
    m_customize->setText(on ? q("Done") : q("Customize"));
    m_customize->setVisible(p);
    m_search->setVisible(p);
    const QString look = on ? q("primary") : QString();
    if (m_customize->objectName() != look) {
        m_customize->setObjectName(look);
        m_customize->style()->unpolish(m_customize);
        m_customize->style()->polish(m_customize);
    }
}

void JellyfinPage::showMenu()
{
    QStringList now{m_c->isAdmin() ? q("admin") : QString(), palette().color(QPalette::WindowText).name(), palette().color(QPalette::HighlightedText).name()};
    for (const Item& v : m_c->views()) now << v.id + v.name + v.collection;
    if (now.join(QLatin1Char('\n')) == m_menuOf) return;
    m_menuOf = now.join(QLatin1Char('\n'));
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    const QColor ink = palette().color(QPalette::WindowText), chosen = palette().color(QPalette::HighlightedText);
    const auto add = [&](const QString& place, const QString& name, const QString& icon) {
        QIcon both = icons::icon(icon, ink, 16);
        for (const qreal dpr : {1.0, 1.25, 1.5, 2.0}) both.addPixmap(icons::pixmap(icon, chosen, 16, dpr), QIcon::Selected);
        auto* it = new QListWidgetItem(both, name, m_list);
        it->setData(Qt::UserRole, place);
        it->setSizeHint(QSize(60, 28));
        it->setToolTip(name.size() > 16 ? name : QString());
        if (place == this->place()) m_list->setCurrentItem(it);
    };
    add(q("home"), q("Home"), q("home"));
    for (const Item& v : m_c->views())
        if (v.collection != QLatin1String("livetv")) add(q("library/") + v.id, v.name, libraryIcon(v.collection));   // (live TV is for a TV)
    add(q("favorites"), q("Favorites"), q("star"));
    if (!m_list->currentItem()) chooseLibrary();                  // (a title's page: the library it was opened from)
    if (!m_c->isAdmin()) return;
    auto* head = new QListWidgetItem(q("ADMIN"), m_list);
    QFont f = m_list->font();
    f.setPointSizeF(f.pointSizeF() * 0.82);                       // as SOURCES and LIBRARY in the sidebar
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    head->setFont(f);
    head->setFlags(Qt::NoItemFlags);
    head->setSizeHint(QSize(60, 34));
    head->setTextAlignment(Qt::AlignLeft | Qt::AlignBottom);
    for (const jellyadmin::Entry& e : jellyadmin::entries()) add(e.id, e.name, e.icon);
    if (!m_list->currentItem()) chooseLibrary();                  // (or the page here that the title was opened from)
}

// The film ends first: Jellyfin still gets to know how far it was watched.
void JellyfinPage::signOut()
{
    if (!mayLeave()) return;
    if (m_player && m_player->film() && m_player->film()->page() == key()) m_player->quit();
    m_c->signOut();
}

void JellyfinPage::signedOut()
{
    m_undo = {};                                                  // (of another sign-in it would do something else)
    if (m_player && m_player->film() && m_player->film()->page() == key()) m_player->close();   // (signed out by the server)
    m_way.clear();
    m_at = -1;
    m_goFilms.clear();
    m_goAsked.invalidate();
    m_homeOf.clear();
    m_menuOf.clear();
    m_search->clear();
    m_s.jellyfinPlace.clear();
    // What somebody else's sign-in showed isn't there for the next one. They are cut off from this page only: a plain
    // disconnect() also took away what tells the style sheet that a widget is gone, and the next change of the theme went to
    // the ones deleted here (a crash, 2026-12-30).
    for (JellyPlace* p : std::as_const(m_made)) {
        m_places->removeWidget(p);
        p->disconnect(this);
        p->deleteLater();
    }
    m_made.clear();
    saveSettingsSoon();
}

void JellyfinPage::say(const QString& text, bool problem)
{
    if (!text.isEmpty()) tell(text, problem ? QStringLiteral("err") : QStringLiteral("ok"));
}

void JellyfinPage::log(const QString& text, bool detailed)
{
    if (!detailed) say(text, false);
}

QString JellyfinPage::statusText() const
{
    if (m_c->isRestarting()) return q("● Jellyfin Is Restarting");
    switch (m_c->state()) {
    case P::SignedOut: return q("● Not Signed In");
    case P::Asking: return q("● Asking Jellyfin");
    case P::Away: return q("● Jellyfin Doesn't Answer");
    case P::Ready: break;
    }
    return QStringLiteral("● %1").arg(m_c->info().name.isEmpty() ? q("Jellyfin") : m_c->info().name);
}

QString JellyfinPage::statusTone() const { return m_c->isRestarting() || m_c->state() == P::Asking ? q("busy") : m_c->state() == P::Ready && !m_c->isRestarting() ? q("ok") : m_c->state() == P::SignedOut ? q("idle") : q("warn"); }

// ---------------------------------------------------------------------------------------------------------------
// What can be done

void JellyfinPage::look()
{
    m_c->wake();
    if (!m_c->isSignedIn()) return m_c->look(false);
    m_c->load(P::Info);
    m_c->load(P::Views);
    if (JellyPlace* p = shown()) p->look();
}

void JellyfinPage::lookForOverview()
{
    m_c->wake();
    if (m_c->state() != P::Ready) return;
    if (!m_sessionsAsked.isValid() || m_sessionsAsked.elapsed() > 10000) {
        m_sessionsAsked.start();
        m_c->load(P::Sessions);
    }
    if (!m_countsAsked.isValid() || m_countsAsked.elapsed() > 5 * 60 * 1000) {
        m_countsAsked.start();
        m_c->load(P::Counts);
    }
}

bool JellyfinPage::scanAfter(P::Done done)
{
    m_c->wake();
    if (!m_c->isSignedIn() || !m_c->isAdmin()) return false;
    m_c->change("POST", q("/Library/Refresh"), {}, {}, {}, [done](bool ok, const QString& why) { done(ok, ok ? q("Jellyfin is looking for the new videos.") : why); });
    return true;
}

void JellyfinPage::scanAll()
{
    if (m_c->state() != P::Ready || !m_c->isAdmin()) return;
    m_c->change("POST", q("/Library/Refresh"), {}, {}, {P::Tasks}, [self = QPointer<JellyfinPage>(this)](bool ok, const QString& why) {
        if (self) self->say(ok ? q("Jellyfin is looking for new and changed files.") : why, !ok);
    });
}

void JellyfinPage::askRestart()
{
    auto* d = new AskDialog(q("Restart Jellyfin"), q("Restart"), window(), true);
    d->setBusyText(q("Asking Jellyfin…"));
    d->say(q("Jellyfin is away for about a minute. Whatever is being watched stops."));
    d->setWork([this](P::Done done) { m_c->restart(done); });
    d->open();
}

QMenu* JellyfinPage::moreMenu()
{
    auto* m = new QMenu(this);
    const bool ready = m_c->state() == P::Ready;
    const QString admin = !ready ? q("Jellyfin doesn't answer right now.") : m_c->isAdmin() ? QString() : q("Only administrators can do that.");
    const auto ask = [this](const QString& title, const QString& text, const QString& yes, std::function<void(P::Done)> work) {
        auto* d = new AskDialog(title, yes, window(), true);
        d->setBusyText(q("Asking Jellyfin…"));
        d->say(text);
        d->setWork(std::move(work));
        d->open();
    };
    m->addAction(q("&Refresh"), this, &JellyfinPage::look);
    jellyparts::add(m, q("&Scan All Libraries"), admin, [this] { scanAll(); }, q("Looks for new, changed and removed files in every library."));
    m->addSeparator();
    jellyparts::add(m, q("Restart &Jellyfin…"), admin, [this] { askRestart(); });
    jellyparts::add(m, q("Shut &Down Jellyfin…"), admin, [this, ask] {
        ask(q("Shut Down Jellyfin"), q("Nobody can watch until Jellyfin is started again on the server itself. In Docker it starts again automatically when its restart policy says so."), q("Shut Down"), [this](P::Done done) { m_c->shutDown(done); });
    });
    m->addSeparator();
    m->addAction(q("Sign &Out"), this, &JellyfinPage::signOut);
    return m;
}

void JellyfinPage::setCardsLocked(bool locked)
{
    Page::setCardsLocked(locked);
    m_sides->setLocked(locked);
}

void JellyfinPage::applyLook()
{
    if (!m_c->isSignedIn()) return;
    showMenu();                                                   // its icons are drawn in the theme's colors
    showPath();
}

bool JellyfinPage::ownLayoutIsUsual() const { return m_stack->currentWidget() != m_body || m_s.panelWidth(q("jellyfin_menu"), 0) == 0; }

std::function<void()> JellyfinPage::resetOwnLayout()
{
    if (m_stack->currentWidget() != m_body) return {};
    const auto to = [this](int width) {
        m_s.setPanelWidth(q("jellyfin_menu"), width);
        m_split->setProperty("sized", false);
        showState();
        emit LayoutWatch::it()->changed();
    };
    const int was = m_s.panelWidth(q("jellyfin_menu"), 0);
    to(0);
    return [to, was] { to(was); };
}

void JellyfinPage::resetView()
{
    m_signIn->board()->resetView();
    for (JellyPlace* p : std::as_const(m_made)) p->board()->resetView();
    // Those that weren't opened yet.
    const auto drop = [](QStringList& l) { l.removeIf([](const QString& e) { return e.startsWith(QLatin1String("jellyfin_")); }); };
    drop(m_s.foldedCards);
    drop(m_s.lockedCards);
    for (auto& [name, cards] : m_s.boardCards)
        if (name.startsWith(QLatin1String("jellyfin_"))) cards.clear();
    m_sides->reset();
    m_s.setPanelWidth(q("jellyfin_menu"), 0);
    m_split->setProperty("sized", false);
    if (m_c->isSignedIn()) showState();
}

void JellyfinPage::focusSearch()
{
    if (JellyPlace* p = shown(); p && p->focusSearch()) return;
    if (m_search->isVisibleTo(this)) {
        m_search->setFocus();
        m_search->selectAll();
    }
}

std::optional<Page::Unfinished> JellyfinPage::unfinished()
{
    for (auto it = m_made.cbegin(); it != m_made.cend(); ++it) {
        if (!it.value()->isBusy()) continue;
        if (const auto* d = qobject_cast<DetailsPlace*>(it.value())) return Unfinished{q("Quit without saving?"), QStringLiteral("%1: %2").arg(details::nameOf(d->item()), d->isSaving() ? q("it is being saved right now.") : d->changes()), q("Quit Without Saving")};
        QString name = it.key();
        for (const jellyadmin::Entry& e : jellyadmin::entries())
            if (e.id == it.key()) name = e.name;
        return Unfinished{q("Quit without saving?"), QStringLiteral("The changes on Jellyfin's page %1 aren't saved.").arg(name), q("Quit Without Saving")};
    }
    return std::nullopt;
}

void JellyfinPage::saveState() { keepWidth(); }

void JellyfinPage::keepWidth()
{
    if (m_stack->currentWidget() != m_body || !m_side->isVisible()) return;
    const int w = m_side->width();
    if (w == m_s.panelWidth(q("jellyfin_menu"), kMenuWidth)) return;
    m_s.setPanelWidth(q("jellyfin_menu"), w == kMenuWidth ? 0 : w);
    emit LayoutWatch::it()->changed();
    saveSettingsSoon();
}

void JellyfinPage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

void JellyfinPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    m_c->wake();
    if (!m_c->isSignedIn()) m_signIn->opened();
    if (JellyPlace* p = shown(); p && m_c->state() == P::Ready) p->look();
    m_tick.start();
}

void JellyfinPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_tick.stop();
}

bool JellyfinPage::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonPress && isVisible()) {
        const auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::BackButton || me->button() == Qt::ForwardButton) {
            auto* w = qobject_cast<QWidget*>(o);
            if (w && (w == this || isAncestorOf(w))) {
                if (me->button() == Qt::BackButton) back();
                else forward();
                return true;
            }
        }
    }
    if (o == m_search && e->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        e->accept();                                              // the field's own, below
        return true;
    }
    if (o == m_search && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        m_typed.stop();
        m_search->clear();
        if (place().startsWith(QLatin1String("search/"))) back();
        return true;
    }
    return Page::eventFilter(o, e);
}

void JellyfinPage::showSampleForScreenshot(const QString& place)
{
    m_sample = true;
    if (auto* d = qobject_cast<DetailsPlace*>(m_places->currentWidget())) d->drop();      // (nobody is there to be asked)
    JellyfinClient::setLooksAround(false);
    if (place == QLatin1String("sign-in")) {
        jellyfinsample::found(*m_c);
        m_signIn->fill(q("http://192.168.1.20:8096"), q("sam"), q("sample-password"));
        return;
    }
    jellyfinsample::show(*m_c);
    const bool details = place.startsWith(QLatin1String("details/"));
    if (!details && !place.startsWith(QLatin1String("item/"))) return go(place.isEmpty() ? q("home") : place);
    const Item i = jellyfinsample::item(place.section(QLatin1Char('/'), 1));
    go(q("library/") + (i.type == QLatin1String("Movie") ? q("movies") : i.type == QLatin1String("MusicAlbum") ? q("music") : q("shows")));
    open(i);
    if (details) openDetails(i);
}
