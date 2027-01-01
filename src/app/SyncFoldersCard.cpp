#include "SyncFoldersCard.h"

#include "FileDialogs.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "PathField.h"
#include "ReadOnly.h"
#include "RepeatDialog.h"
#include "SyncFoldersDialogs.h"
#include "Themes.h"
#include "core/Folders.h"
#include "core/Format.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

using namespace core::sync;

namespace {

QColor themed(const QString& name)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(name)) : QColor(Qt::gray);
}

// An entry of an open RuleCombo: ✓ | icon | what it is called | what it means.
class RuleDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    static constexpr int kTick = 26, kIcon = 24, kEdge = 10, kGap = 28;

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QFontMetrics fm(o.font);
        const QString about = i.data(RuleCombo::kAboutRole).toString();
        const int icon = i.data(Qt::DecorationRole).isNull() ? 0 : kIcon;
        return {kTick + icon + fm.horizontalAdvance(i.data().toString()) + (about.isEmpty() ? 0 : kGap + fm.horizontalAdvance(about)) + 2 * kEdge, fm.height() + 12};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& i) const override
    {
        const bool on = option.state & QStyle::State_Selected, enabled = i.flags() & Qt::ItemIsEnabled;
        const auto* box = qobject_cast<const QComboBox*>(parent());
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on && enabled) {
            p->setPen(Qt::NoPen);
            p->setBrush(themed(QStringLiteral("accent")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(3, 1, -3, -1), 5, 5);
        }
        const QColor text = !enabled ? themed(QStringLiteral("muted")) : on ? themed(QStringLiteral("accent_text")) : themed(QStringLiteral("text"));
        const QColor about = on && enabled ? themed(QStringLiteral("accent_text")) : themed(QStringLiteral("muted"));
        QRect r = option.rect.adjusted(kEdge, 0, -kEdge, 0);
        if (box && box->currentIndex() == i.row()) icons::paint(p, QStringLiteral("check"), QRectF(r.left(), r.center().y() - 7, 15, 15), text);
        r.setLeft(r.left() + kTick);
        if (const QString icon = i.data(Qt::UserRole + 72).toString(); !icon.isEmpty()) {
            icons::paint(p, icon, QRectF(r.left(), r.center().y() - 7, 16, 16), text);
            r.setLeft(r.left() + kIcon);
        }
        p->setFont(option.font);
        p->setPen(text);
        p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, i.data().toString());
        p->setPen(about);
        p->drawText(r, Qt::AlignVCenter | Qt::AlignRight, i.data(RuleCombo::kAboutRole).toString());
        p->restore();
    }
};

// "today at 9:00 AM", "December 21": as a part of a sentence.
QString whenWords(const QDateTime& t)
{
    const QDate today = QDate::currentDate();
    const QString time = QLocale().toString(t.time(), QLocale::ShortFormat);
    if (t.date() == today) return QStringLiteral("today at %1").arg(time);
    if (t.date() == today.addDays(-1)) return QStringLiteral("yesterday at %1").arg(time);
    return core::fmt::moment(t).section(QStringLiteral(", ") + time, 0, 0);
}

QLabel* small(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("muted"));
    l->setTextFormat(Qt::PlainText);
    return l;
}

constexpr int kArrow = 80, kGap = 14, kTop = 8, kLine = 8, kRow = 18, kBetween = 12;

}  // namespace

// ---- The drop-down ----

RuleCombo::RuleCombo(QWidget* parent) : QComboBox(parent)
{
    setItemDelegate(new RuleDelegate(this));
    setSizeAdjustPolicy(QComboBox::AdjustToContentsOnFirstShow);   // (AdjustToContents sets its own size again a moment later)
}

void RuleCombo::add(const QString& text, const QVariant& data, const QString& about, const QString& icon)
{
    addItem(text, data);
    const int i = count() - 1;
    setItemData(i, about, kAboutRole);
    setItemData(i, icon, Qt::UserRole + 72);
    m_icons << icon;
    applyLook();
}

void RuleCombo::setAllowed(int index, bool on, const QString& why)
{
    auto* m = qobject_cast<QStandardItemModel*>(model());
    if (!m || !m->item(index)) return;
    m->item(index)->setEnabled(on);
    setItemData(index, on ? QString() : why, Qt::ToolTipRole);
}

void RuleCombo::choose(const QVariant& data)
{
    const QSignalBlocker quiet(this);
    setCurrentIndex(qMax(0, findData(data)));
}

void RuleCombo::applyLook()
{
    for (int i = 0; i < m_icons.size(); ++i)
        if (!m_icons.at(i).isEmpty()) setItemIcon(i, icons::icon(m_icons.at(i), themed(QStringLiteral("text")), 16));
}

// ---- How it stands ----

PairStatus::PairStatus(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);                 // the card is taken hold of here, too
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void PairStatus::say(const QString& text, const QString& tone)
{
    if (text == m_text && tone == m_tone) return;
    m_text = text;
    m_tone = tone;
    setAccessibleName(text);
    updateGeometry();
    update();
}

QSize PairStatus::sizeHint() const { return {fontMetrics().horizontalAdvance(m_text) + 24, fontMetrics().height() + 2}; }

void PairStatus::paintEvent(QPaintEvent*)
{
    if (m_text.isEmpty()) return;
    const themes::Theme* t = themes::now();
    if (!t) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool words = m_tone == QLatin1String("ok") || m_tone == QLatin1String("err") || m_tone == QLatin1String("warn");
    const QColor mark = m_tone == QLatin1String("idle") ? themed(QStringLiteral("muted")) : words ? themes::mark(*t, m_tone) : themed(QStringLiteral("accent"));
    const qreal y = rect().center().y() + 0.5;
    if (m_tone == QLatin1String("ok") || m_tone == QLatin1String("err"))
        icons::paint(&p, m_tone == QLatin1String("ok") ? QStringLiteral("check") : QStringLiteral("close"), QRectF(0, y - 8, 16, 16), themed(m_tone));
    else {
        p.setPen(Qt::NoPen);
        p.setBrush(mark);
        p.drawEllipse(QPointF(5, y), 4, 4);
    }
    p.setPen(words ? themed(m_tone) : m_tone == QLatin1String("idle") ? themed(QStringLiteral("muted")) : themed(QStringLiteral("text")));
    const int from = m_tone == QLatin1String("ok") || m_tone == QLatin1String("err") ? 22 : 16;
    p.drawText(rect().adjusted(from, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(m_text, Qt::ElideRight, width() - from));
}

// ---- The card ----

PairCard::PairCard(SyncFolders* tab, const QString& id, QLabel* title) : m_tab(tab), m_id(id), m_title(title)
{
    // Beside the name, in the card's title row.
    m_status = new PairStatus;
    if (auto* head = qobject_cast<QHBoxLayout*>(title->parentWidget()->layout())) {
        head->setStretch(head->indexOf(title), 0);
        head->insertWidget(head->indexOf(title) + 1, m_status, 1);
        head->insertSpacing(head->indexOf(title) + 1, 8);
    }

    const auto field = [this](QLabel** icon) {
        auto* f = new PathField(this);
        f->setTextMargins(24, 0, 0, 0);
        *icon = new QLabel(f);
        (*icon)->setAttribute(Qt::WA_TransparentForMouseEvents);
        (*icon)->setFixedSize(18, 18);
        return f;
    };
    const auto choose = [this](const QString& tip) {
        auto* b = new QPushButton(QStringLiteral("Choose…"), this);
        b->setToolTip(tip);
        return b;
    };
    m_pcName = small(QStringLiteral("Folder on This PC"), this);
    m_pc = field(&m_pcIcon);
    m_pcChoose = choose(QStringLiteral("Chooses the folder on this PC."));
    m_arrow = new QLabel(this);
    m_arrow->setAlignment(Qt::AlignCenter);
    m_serverName = small(QStringLiteral("Folder on the Server"), this);
    m_server = field(&m_serverIcon);
    m_serverChoose = choose(QStringLiteral("Chooses the folder on the server."));
    connect(m_pc, &QLineEdit::editingFinished, this, [this] { typed(true); });
    connect(m_server, &QLineEdit::editingFinished, this, [this] { typed(false); });
    connect(m_pcChoose, &QPushButton::clicked, this, &PairCard::choosePc);
    connect(m_serverChoose, &QPushButton::clicked, this, &PairCard::chooseServer);

    const auto rule = [this](const QString& name, int wide, const QString& tip) {
        Rule r{small(name, this), new RuleCombo(this), wide};
        r.box->setToolTip(tip);
        r.name->setBuddy(r.box);
        connect(r.box, &QComboBox::currentIndexChanged, this, &PairCard::ruleChanged);
        m_rules << r;
        return r.box;
    };
    m_filling = true;
    RuleCombo* c = rule(QStringLiteral("How to Sync"), 314, QStringLiteral("Which files are copied, and where to."));
    for (const syncpair::HowText& t : syncpair::hows()) c->add(t.title, int(t.how), t.brief, t.icon);
    c = rule(QStringLiteral("Changed on Both Sides"), 240, QStringLiteral("What happens to a file that was changed on both sides since the last sync."));
    c->add(QStringLiteral("Keep the Newer"), int(Conflict::Newer), QStringLiteral("The older goes to the Trash"));
    c->add(QStringLiteral("Ask Me"), int(Conflict::Ask), QStringLiteral("Nothing is copied until then"));
    c->add(QStringLiteral("Keep Both"), int(Conflict::Both), QStringLiteral("The older gets its date in the name"));
    c = rule(QStringLiteral("When"), 240, QStringLiteral("When it syncs automatically. That works only while " APP_NAME " is running."));
    for (const syncpair::When& w : syncpair::whens()) c->add(w.text, w.key);
    disconnect(c, &QComboBox::currentIndexChanged, this, &PairCard::ruleChanged);      // (it says itself what was chosen)
    m_custom = new CustomWhen(c, QStringLiteral(APP_NAME " syncs while it's open; a sync that was missed runs at the next start."));
    connect(m_custom, &CustomWhen::picked, this, [this](const QString& when, const core::Repeat& r) {
        const SyncPair* now = m_tab->pair(m_id);
        if (!now || m_filling) return;
        SyncPair p = *now;
        p.when = when;
        p.repeat = r;
        m_tab->store(p);
    });
    m_about = small({}, this);
    m_about->setWordWrap(true);
    m_trash = new QCheckBox(syncpair::trashText(), this);
    connect(m_trash, &QCheckBox::toggled, this, &PairCard::ruleChanged);
    m_filling = false;

    m_compare = new QPushButton(QStringLiteral("Compare…"), this);
    connect(m_compare, &QPushButton::clicked, this, [this] { m_tab->compare({m_id}); });

    m_run = new QWidget(this);
    m_run->hide();
    auto* h = new QHBoxLayout(m_run);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto* lines = new QVBoxLayout;
    lines->setSpacing(6);
    m_doing = new ElideLabel(Qt::ElideMiddle);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 1000);
    m_bar->setTextVisible(false);
    m_far = new ElideLabel;
    m_far->setObjectName(QStringLiteral("muted"));
    lines->addStretch();
    lines->addWidget(m_doing);
    lines->addWidget(m_bar);
    lines->addWidget(m_far);
    lines->addStretch();
    h->addLayout(lines, 1);
    m_pause = new QPushButton(QStringLiteral("Pause"));
    m_pause->setMinimumWidth(qMax(m_pause->sizeHint().width(), QPushButton(QStringLiteral("Resume")).sizeHint().width()));
    m_stop = new QPushButton(QStringLiteral("Stop"));
    m_stop->setToolTip(QStringLiteral("Stops now. What's copied stays, and the next sync carries on where this one ended."));
    h->addWidget(m_pause, 0, Qt::AlignVCenter);
    h->addWidget(m_stop, 0, Qt::AlignVCenter);
    connect(m_pause, &QPushButton::clicked, this, [this] { m_tab->pause(m_id, !m_tab->now(m_id).paused); });
    connect(m_stop, &QPushButton::clicked, this, [this] { m_tab->stop(m_id); });

    m_problem = new QLabel(this);
    m_problem->setTextFormat(Qt::RichText);
    m_problem->setWordWrap(true);
    m_problem->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    connect(m_problem, &QLabel::linkActivated, this, [this] { m_tab->showReport(m_id); });
    m_problem->hide();
    QSizePolicy size(QSizePolicy::Preferred, QSizePolicy::Preferred);   // (Fixed would keep it as low as sizeHint(), and centered)
    size.setHeightForWidth(true);
    setSizePolicy(size);
    applyLook();
}

QSize PairCard::minimumSizeHint() const
{
    int least = m_trash->sizeHint().width();
    for (const Rule& r : m_rules) least = qMax(least, r.box->leastWidth());
    return {qMax(least, 240), arrange(QWIDGETSIZE_MAX, false)};       // (as low as it can be; heightForWidth() has the rest. More, and the page scrolls with nothing below)
}

// Wide: the two folders beside each other, and the rules in one line. Narrower: the rules in two lines, then the folders
// under each other, then the rules too.
int PairCard::arrange(int w, bool really) const
{
    const int name = m_pcName->sizeHint().height(), box = m_pc->sizeHint().height();
    const auto put = [really](QWidget* x, int left, int top, int width, int height) { if (really) x->setGeometry(left, top, width, height); };
    int y = kTop;
    const int button = qMax(m_pcChoose->sizeHint().width(), m_compare->sizeHint().width());
    const auto half = [&](QLabel* label, PathField* f, QLabel* icon, QPushButton* choose, int left, int width) {
        put(label, left, y, width, name);
        put(f, left, y + name + kLine, width - button - 8, box);
        put(icon, 10, (box - 18) / 2, 18, 18);
        put(choose, left + width - button, y + name + kLine, button, box);
    };
    const bool beside = w >= 2 * 230 + kArrow;
    const int wide = beside ? (w - kArrow) / 2 : w;
    half(m_pcName, m_pc, m_pcIcon, m_pcChoose, 0, wide);
    if (beside) put(m_arrow, wide, y + name + kLine, kArrow, box);
    else y += name + kLine + box + kBetween;
    if (really) m_arrow->setVisible(beside);
    half(m_serverName, m_server, m_serverIcon, m_serverChoose, beside ? w - wide : 0, wide);
    y += name + kLine + box + kRow;

    const int rulesTop = y, one = name + kLine + box;
    QList<int> least;
    for (const Rule& r : m_rules) least << qMax(r.box->leastWidth(), r.name->sizeHint().width());
    const auto rule = [&](int i, int left, int width) {
        put(m_rules.at(i).name, left, y, width, name);
        put(m_rules.at(i).box, left, y + name + kLine, width, box);
    };
    QList<int> on;                                                  // those that matter for the choice
    int all = -kGap, half1 = 0;
    for (int i = 0; i < m_rules.size(); ++i)
        if (m_rules.at(i).on) on << i, all += least.at(i) + kGap, half1 = qMax(half1, least.at(i));
    if (all + 2 * kGap + button <= w) {
        // Each as wide as it likes to be, and with less room each gives the same share of what it can.
        int spare = w - all - 2 * kGap - button, wish = 0, left = 0;
        for (const int i : on) wish += qMax(0, m_rules.at(i).wide - least.at(i));
        spare = qMin(spare, wish);
        for (const int i : on) {
            const int width = least.at(i) + (wish > 0 ? int(qint64(qMax(0, m_rules.at(i).wide - least.at(i))) * spare / wish) : 0);
            rule(i, left, width);
            left += width + kGap;
        }
        put(m_compare, w - button, y + name + kLine, button, box);
        y += one;
    } else if (2 * half1 + 2 * kGap + button <= w) {
        const int width = (w - button - 2 * kGap) / 2;
        for (qsizetype k = 0; k < on.size(); ++k) {
            if (k == 2) y += one + kBetween;
            rule(on.at(k), k % 2 ? width + kGap : 0, width);
        }
        put(m_compare, w - button, y + name + kLine, button, box);
        y += one;
    } else {
        for (const int i : on) {
            rule(i, 0, w);
            y += one + kBetween;
        }
        put(m_compare, w - button, y, button, box);
        y += box;
    }
    y += kLine;
    const int lines = m_about->heightForWidth(w);
    put(m_about, 0, y, w, lines);
    y += lines;
    if (syncpair::canTrash(m_how)) {
        const int h = m_trash->sizeHint().height();
        put(m_trash, 0, y + kLine, qMin(w, m_trash->sizeHint().width()), h);
        y += kLine + h;
    }
    put(m_run, 0, rulesTop, w, y - rulesTop);
    if (!m_problem->text().isEmpty()) {
        y += kBetween;
        const int h = m_problem->heightForWidth(w);
        put(m_problem, 0, y, w, h);
        y += h;
    }
    return y + 3;
}

void PairCard::resizeEvent(QResizeEvent*) { arrange(width(), true); }

void PairCard::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::StyleChange || e->type() == QEvent::FontChange) {
        updateGeometry();
        arrange(width(), true);
    }
}

void PairCard::applyLook()
{
    const qreal dpr = devicePixelRatioF();
    m_pcIcon->setPixmap(icons::pixmap(QStringLiteral("device"), themed(QStringLiteral("muted")), 16, dpr));
    m_serverIcon->setPixmap(icons::pixmap(QStringLiteral("drive"), themed(QStringLiteral("muted")), 16, dpr));
    m_arrow->setPixmap(icons::pixmap(syncpair::text(m_how).icon, themed(QStringLiteral("accent")), 24, dpr));
    for (const Rule& r : m_rules) r.box->applyLook();
    m_status->update();
}

void PairCard::show(const SyncPair& p, const SyncFolders::Now& n)
{
    using Now = SyncFolders::Now;
    m_filling = true;
    m_title->setText(p.name.toUpper());
    m_title->setToolTip(p.name);
    const core::SshProfile* server = m_tab->server(p);
    const QString on = p.server.isEmpty() ? QStringLiteral("the Server") : p.server;
    m_serverName->setText(QStringLiteral("Folder on %1").arg(on));
    if (!m_pc->hasFocus()) m_pc->setText(QDir::toNativeSeparators(p.pc));
    if (!m_server->hasFocus()) m_server->setText(p.serverFolder);
    const syncpair::How how = syncpair::howOf(p);
    const bool other = how != m_how || m_about->text().isEmpty();
    if (other) {
        m_how = how;
        m_arrow->setPixmap(icons::pixmap(syncpair::text(m_how).icon, themed(QStringLiteral("accent")), 24, devicePixelRatioF()));
        m_about->setText(syncpair::text(m_how).about);
        m_trash->setToolTip(syncpair::trashTip(m_how));
        m_rules[1].on = syncpair::canClash(m_how);
    }
    m_arrow->setToolTip(p.direction == Direction::Both ? QStringLiteral("Files are copied both ways.") : p.direction == Direction::ToServer ? QStringLiteral("Files are only copied to the server.") : QStringLiteral("Files are only copied to this PC."));
    m_rules.at(0).box->choose(int(how));
    m_rules.at(1).box->choose(int(p.conflict));
    m_custom->show(p.when, p.repeat);
    m_trash->setChecked(p.deletions == Deletions::Trash);

    // A server that's Read Only: only what changes nothing there works.
    const QString locked = ReadOnly::why(p.server);
    for (const int i : {int(syncpair::How::SendNew), int(syncpair::How::SendChanged), int(syncpair::How::Same)}) m_rules.at(0).box->setAllowed(i, locked.isEmpty(), locked);

    const bool works = n.phase != Now::Idle;
    const QString wait = QStringLiteral("Wait until it's done, or stop it.");
    for (QWidget* w : QList<QWidget*>{m_pc, m_pcChoose, m_server, m_serverChoose}) {
        w->setEnabled(!works);
        if (!w->property("own").isValid()) w->setProperty("own", w->toolTip());
        w->setToolTip(works ? wait : w->property("own").toString());
    }
    m_serverChoose->setEnabled(!works && server);
    if (!works && !server) m_serverChoose->setToolTip(QStringLiteral("Its server isn't in the list any more."));
    const QString why = m_tab->problem(p);
    m_compare->setEnabled(!works && why.isEmpty());
    m_compare->setToolTip(!why.isEmpty() ? why : QStringLiteral("Lists what differs between the two folders. Nothing is changed before it's confirmed there."));

    // In the rules' place: how far it is.
    m_working = works;
    for (const Rule& r : m_rules) {
        r.name->setVisible(!works && r.on);
        r.box->setVisible(!works && r.on);
    }
    m_about->setVisible(!works);
    m_trash->setVisible(!works && syncpair::canTrash(m_how));
    m_compare->setVisible(!works);
    m_run->setVisible(works);
    QString status, tone = QStringLiteral("busy");
    if (works) {
        const auto& g = n.progress;
        const double share = g.allBytes > 0 ? double(g.bytes) / double(g.allBytes) : 0;
        m_bar->setProperty("tone", n.paused ? QStringLiteral("muted") : QString());
        m_bar->style()->unpolish(m_bar);
        m_bar->style()->polish(m_bar);
        m_bar->setRange(0, 1000);
        m_bar->setValue(n.phase == Now::Waiting || n.phase == Now::Connecting || g.phase == syncrun::Progress::Listing ? 0 : qBound(0, int(share * 1000), 1000));
        m_pause->setText(n.paused ? QStringLiteral("Resume") : QStringLiteral("Pause"));
        m_pause->setEnabled(n.phase == Now::Running || n.phase == Now::Looking);
        m_pause->setToolTip(m_pause->isEnabled() ? (n.paused ? QStringLiteral("Goes on where it is.") : QStringLiteral("Stops for a while, and goes on at the same place.")) : QStringLiteral("Nothing is being copied yet."));
        const auto of = [&](const QString& one, const QString& many) { return QStringLiteral("%1 of %2").arg(core::fmt::count(qMin(g.files + 1, g.allFiles)), core::fmt::countOf(g.allFiles, one, many)); };
        QString doing, far;
        switch (n.phase) {
        case Now::Waiting:
            status = QStringLiteral("Waiting");
            doing = QStringLiteral("It starts when the pair before it is done.");
            break;
        case Now::Connecting:
            status = QStringLiteral("Connecting to %1…").arg(on);
            doing = status;
            break;
        default:
            if (g.phase == syncrun::Progress::Listing) {
                status = QStringLiteral("Comparing…");
                doing = QStringLiteral("Looking at both folders…");
            } else if (g.phase == syncrun::Progress::Checking) {
                status = QStringLiteral("Comparing…");
                doing = g.path;
                far = QStringLiteral("Looking into %1 with the same size and another date").arg(of(QStringLiteral("file"), QStringLiteral("files")));
            } else {
                status = n.paused ? QStringLiteral("Paused") : QStringLiteral("Syncing, %1").arg(core::fmt::percent(share * 100));
                doing = g.away ? QStringLiteral("The connection was lost. Trying again…") : g.path;
                far = of(QStringLiteral("file"), QStringLiteral("files"));
                if (n.speed > 0 && n.pace > 0 && !n.paused) far += QStringLiteral("  ·  %1  ·  %2 left").arg(core::fmt::speed(n.speed), core::fmt::timeLeft(qint64(double(g.allBytes - g.bytes) / n.pace)));
                if (n.paused) tone = QStringLiteral("idle");
            }
        }
        m_doing->setText(doing);
        m_far->setText(far.isEmpty() ? QStringLiteral(" ") : far);
    } else if (!n.problem.isEmpty()) {
        status = n.bad ? n.ran ? QStringLiteral("Didn't sync") : QStringLiteral("Couldn't compare") : QStringLiteral("Needs a look");
        tone = n.bad ? QStringLiteral("err") : QStringLiteral("warn");
    } else if (p.differ < 0 || !p.looked.isValid()) {
        status = p.looked.isValid() ? QStringLiteral("Other rules now, compare again") : QStringLiteral("Not compared yet");
        tone = QStringLiteral("idle");
    } else if (p.differ + p.clashes + p.gone == 0) {
        // (One way: the side that's copied to may have files of its own.)
        status = (m_how == syncpair::How::Same ? QStringLiteral("The same, %1") : m_how == syncpair::How::Get ? QStringLiteral("Nothing to get, %1") : QStringLiteral("Nothing to send, %1")).arg(whenWords(p.looked));
        tone = QStringLiteral("ok");
    } else {
        QStringList parts;
        if (p.differ > 0) parts << QStringLiteral("%1 to sync").arg(core::fmt::countOf(p.differ, QStringLiteral("file"), QStringLiteral("files")));
        if (p.clashes > 0) parts << (parts.isEmpty() ? QStringLiteral("%1 changed on both sides").arg(core::fmt::countOf(p.clashes, QStringLiteral("file"), QStringLiteral("files"))) : QStringLiteral("%1 changed on both sides").arg(core::fmt::count(p.clashes)));
        if (p.gone > 0) parts << (parts.isEmpty() ? QStringLiteral("%1 deleted on one side").arg(core::fmt::countOf(p.gone, QStringLiteral("file"), QStringLiteral("files"))) : QStringLiteral("%1 deleted on one side").arg(core::fmt::count(p.gone)));
        status = parts.join(QStringLiteral(", "));
        tone = QStringLiteral("todo");
    }
    m_status->say(status, tone);

    // Under it, only when there is something: what is wrong.
    QString say = works ? QString() : n.problem;
    bool bad = n.bad;
    if (say.isEmpty() && !works && !why.isEmpty() && !(p.pc.isEmpty() || p.serverFolder.isEmpty())) say = why, bad = false;
    say = say.toHtmlEscaped();
    if (!works && !n.problem.isEmpty() && n.report && n.report->count(syncrun::Report::Failed) > 0)
        say += QStringLiteral(" &nbsp;<a href=\"report\" style=\"color:%1; text-decoration:none\">Report…</a>").arg(themed(QStringLiteral("accent")).name());
    const QString kind = bad ? QStringLiteral("err") : QStringLiteral("warn");
    if (say != m_problem->text() || m_problem->property("tone").toString() != kind) {
        m_problem->setProperty("tone", kind);
        m_problem->style()->unpolish(m_problem);
        m_problem->style()->polish(m_problem);
        m_problem->setText(say);
        fixes::Labels::mark(m_problem, m_tab->placeFor(p));
        m_problem->setVisible(!say.isEmpty());
        updateGeometry();
        arrange(width(), true);
    }
    if (other) {
        updateGeometry();
        arrange(width(), true);
    }
    m_filling = false;
}

void PairCard::typed(bool pc)
{
    const SyncPair* now = m_tab->pair(m_id);
    if (!now || m_filling) return;
    SyncPair p = *now;
    if (pc) p.pc = QDir::cleanPath(QDir::fromNativeSeparators(m_pc->text().trimmed()));
    else p.serverFolder = m_server->text().trimmed().isEmpty() ? QString() : QDir::cleanPath(m_server->text().trimmed());
    if (p.pc == QLatin1String(".")) p.pc.clear();
    if (p.pc == now->pc && p.serverFolder == now->serverFolder) return;
    m_tab->store(p);
}

void PairCard::choosePc()
{
    const SyncPair* p = m_tab->pair(m_id);
    if (!p) return;
    const QString f = QFileDialog::getExistingDirectory(window(), QStringLiteral("Folder on This PC"), p->pc, filedialogs::options(QFileDialog::ShowDirsOnly));
    if (f.isEmpty() || !m_tab->pair(m_id)) return;
    SyncPair q = *m_tab->pair(m_id);
    q.pc = QDir::cleanPath(f);
    m_tab->store(q);
}

void PairCard::chooseServer()
{
    const SyncPair* p = m_tab->pair(m_id);
    const core::SshProfile* s = p ? m_tab->server(*p) : nullptr;
    if (!s) return;
    auto* d = new ServerFolderDialog(*s, p->serverFolder.isEmpty() ? s->mediaFolder : p->serverFolder, window());
    connect(d, &ServerFolderDialog::chosen, this, [this](const QString& folder) {
        if (!m_tab->pair(m_id)) return;
        SyncPair q = *m_tab->pair(m_id);
        q.serverFolder = folder;
        m_tab->store(q);
    });
    d->open();
}

void PairCard::ruleChanged()
{
    const SyncPair* now = m_tab->pair(m_id);
    if (!now || m_filling) return;
    SyncPair p = *now;
    const auto how = syncpair::How(m_rules.at(0).box->currentData().toInt());
    // What is deleted is a question of its own for each choice: another one starts without it.
    p.deletions = m_trash->isChecked() && how == m_how ? Deletions::Trash : Deletions::Never;
    syncpair::give(&p, how);
    p.conflict = Conflict(m_rules.at(1).box->currentData().toInt());
    m_tab->store(p);
}
