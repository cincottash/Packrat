#include "TailscaleDialogs.h"

#include "Asks.h"
#include "Fields.h"
#include "FilesChrome.h"
#include "Net.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QLabel* words(const QString& text, bool muted = false)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (muted) l->setObjectName(QStringLiteral("muted"));
    return l;
}

// A form without borders of its own, its rows spaced alike in every window.
QFormLayout* newForm()
{
    auto* f = new QFormLayout;
    f->setContentsMargins(0, 0, 0, 0);
    f->setHorizontalSpacing(14);
    f->setVerticalSpacing(8);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return f;
}

// A command to type on another machine: in the letters of a console, on its own line, with Copy.
class CommandLine : public QFrame {
public:
    explicit CommandLine(const QString& command)
    {
        setObjectName(QStringLiteral("guideCode"));
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(12, 4, 6, 4);
        h->setSpacing(8);
        m_text = words(command);
        m_text->setObjectName(QStringLiteral("guideCommand"));
        m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        h->addWidget(m_text, 1);
        auto* copy = new ToolIcon(QStringLiteral("copy"), QStringLiteral("Copies the command."));
        copy->setTextBeside(true);
        copy->setText(QStringLiteral("Copied"));
        copy->ensurePolished();
        copy->setMinimumWidth(copy->sizeHint().width());   // (so nothing moves when it says so)
        copy->setText(QStringLiteral("Copy"));
        copy->setFocusPolicy(Qt::TabFocus);
        h->addWidget(copy, 0, Qt::AlignVCenter);
        QObject::connect(copy, &QToolButton::clicked, this, [this, copy] {
            QApplication::clipboard()->setText(m_text->text());
            copy->setText(QStringLiteral("Copied"));
            copy->setIconName(QStringLiteral("check"));
            QTimer::singleShot(1600, copy, [copy] {
                copy->setText(QStringLiteral("Copy"));
                copy->setIconName(QStringLiteral("copy"));
            });
        });
    }
    void setCommand(const QString& command) { m_text->setText(command); }

private:
    QLabel* m_text;
};

// A window that only shows something: exactly as high as its wrapped lines need. What was copied is said beside its buttons.
class ShowDialog : public QDialog {
public:
    ShowDialog(const QString& title, int width, QWidget* parent) : QDialog(parent), v(new QVBoxLayout(this)), said(new QLabel), box(new QDialogButtonBox(QDialogButtonBox::Close, this))
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(title);
        setMinimumWidth(width);
        v->setSpacing(12);
        said->setProperty("tone", QStringLiteral("ok"));
        foot = new QHBoxLayout;
        foot->setSpacing(12);
        foot->addWidget(said, 1);
        foot->addWidget(box);
        QObject::connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }
    void copy(const QString& text)
    {
        QApplication::clipboard()->setText(text);
        copied = true;
        said->setText(QStringLiteral("✓ Copied"));
        QTimer::singleShot(4000, said, [l = said] { l->clear(); });
    }
    void reject() override
    {
        if (!copied && !ask.isEmpty() && !asks::sure(this, {QStringLiteral("Close without copying it?"), ask, QStringLiteral("Close Without Copying"), true, windowTitle()})) return;
        QDialog::reject();
    }

    QVBoxLayout* v;
    QLabel* said;
    QHBoxLayout* foot;
    QDialogButtonBox* box;
    QString ask;               // it can't be read again: why closing it now is worth a question
    bool copied = false;

protected:
    void showEvent(QShowEvent* e) override
    {
        if (layout()->hasHeightForWidth()) resize(width(), layout()->totalHeightForWidth(width()));
        QDialog::showEvent(e);
    }
};

}  // namespace

AskDialog::AskDialog(const QString& title, const QString& okText, QWidget* parent, bool danger) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(title);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(12);
    m_body = new QVBoxLayout;
    m_body->setSpacing(10);
    v->addLayout(m_body);
    m_error = new QLabel;
    m_error->setProperty("tone", QStringLiteral("err"));
    m_error->setTextFormat(Qt::PlainText);
    m_error->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_error->setWordWrap(true);
    // Its line has its place from the start: what is above it doesn't move when there is something to say.
    m_error->setMinimumHeight(m_error->fontMetrics().lineSpacing());
    QSizePolicy stays = m_error->sizePolicy();
    stays.setRetainSizeWhenHidden(true);
    m_error->setSizePolicy(stays);
    m_error->hide();
    v->addWidget(m_error);
    // What goes on is said beside the buttons: there is always room, and the window keeps its size.
    auto* foot = m_foot = new QHBoxLayout;
    foot->setSpacing(12);
    m_doing = new QLabel;
    m_doing->setObjectName(QStringLiteral("muted"));
    m_doing->setTextFormat(Qt::PlainText);
    m_doing->setWordWrap(true);
    foot->addWidget(m_doing, 1);
    // (In the window from the start: a button made the default one while it's in none isn't the window's, and Enter pressed
    // another one, or none, 2026-12-30.)
    auto* buttons = new QDialogButtonBox(this);
    foot->addWidget(buttons);
    v->addLayout(foot);
    m_ok = new QPushButton(okText);
    m_ok->setObjectName(danger ? QStringLiteral("record") : QStringLiteral("primary"));   // (before it's put in: from then on it has its look)
    buttons->addButton(m_ok, QDialogButtonBox::AcceptRole);
    m_cancel = buttons->addButton(QDialogButtonBox::Cancel);
    m_ok->setAutoDefault(!danger);
    m_cancel->setAutoDefault(danger);      // or Enter would mean Cancel once the focus was on it
    (danger ? m_cancel : m_ok)->setDefault(true);
    connect(m_ok, &QPushButton::clicked, this, &AskDialog::accept);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    setMinimumWidth(440);
}

QLabel* AskDialog::say(const QString& text, bool muted)
{
    QLabel* l = words(text, muted);
    m_body->addWidget(l);
    if (isVisible()) l->show();   // in an open window the layout would do that a moment later, and its size be worked out without it
    return l;
}

void AskDialog::question(const QString& text, const QString& more)
{
    auto* h = new QHBoxLayout;
    h->setSpacing(14);
    auto* sign = new QLabel;
    const auto kind = m_cancel->isDefault() ? QStyle::SP_MessageBoxWarning : QStyle::SP_MessageBoxQuestion;
    sign->setPixmap(style()->standardIcon(kind, nullptr, this).pixmap(QSize(40, 40), devicePixelRatioF()));
    h->addWidget(sign, 0, Qt::AlignTop);
    auto* v = new QVBoxLayout;
    v->setSpacing(10);
    QLabel* first = words(text);
    first->setProperty("heading", true);
    v->addWidget(first);
    v->addWidget(words(more));
    h->addLayout(v, 1);
    m_body->addLayout(h);
}

QFormLayout* AskDialog::form()
{
    QFormLayout* f = newForm();
    m_body->addLayout(f);
    return f;
}

QLabel* AskDialog::row(QFormLayout* f, const QString& label, QWidget* field, const QString& hint, int lines)
{
    auto* v = new QVBoxLayout;
    v->setContentsMargins(0, 0, 0, 0);
    QLabel* l = under(v, field, hint, lines);
    auto* name = new QLabel(label);
    name->setBuddy(field);
    field->ensurePolished();
    if (const int h = field->sizeHint().height(); h < 48) name->setFixedHeight(h);     // in line with the field, not with the field and its hint
    f->addRow(name, v);
    return l;
}

QLabel* AskDialog::over(const QString& label, QLineEdit* field, const QString& hint)
{
    auto* v = new QVBoxLayout;
    auto* l = new QLabel(label);
    l->setBuddy(field);
    v->addWidget(l);
    v->addSpacing(4);
    QLabel* line = under(v, field, hint, 1);
    m_body->addLayout(v);
    return line;
}

QLabel* AskDialog::under(QVBoxLayout* v, QWidget* field, const QString& hint, int lines)
{
    v->setSpacing(4);
    v->addWidget(field);
    QLabel* l = words(hint, true);
    l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    l->setMinimumHeight(l->fontMetrics().lineSpacing() * lines + 1);
    l->setProperty("field", QVariant::fromValue<QObject*>(field));
    v->addWidget(l);
    if (!m_under) m_under = l;
    return l;
}

void AskDialog::setHint(QLabel* line, const QString& text, bool wrong)
{
    line->setText(text);
    fields::mark(qobject_cast<QLineEdit*>(line->property("field").value<QObject*>()), wrong);
    if (line->objectName().isEmpty() == wrong) return;
    line->setObjectName(wrong ? QString() : QStringLiteral("muted"));
    line->setProperty("tone", wrong ? QStringLiteral("err") : QString());
    line->style()->unpolish(line);
    line->style()->polish(line);
}

void AskDialog::command(const QString& text) { m_body->addWidget(new CommandLine(text)); }

void AskDialog::showEvent(QShowEvent* e)
{
    // Enter means the main button, whatever else is in the window; and what's typed goes into the first field.
    for (QPushButton* b : findChildren<QPushButton*>())
        if (b != m_ok && b != m_cancel) b->setAutoDefault(false);
    if (!focusWidget() || focusWidget() == m_ok || focusWidget() == m_cancel)
        for (QLineEdit* one : findChildren<QLineEdit*>())
            if (one->isEnabled() && !one->isReadOnly() && one->isVisibleTo(this) && one->focusPolicy() != Qt::NoFocus && !qobject_cast<QComboBox*>(one->parentWidget())) {
                one->setFocus(Qt::OtherFocusReason);
                one->selectAll();
                break;
            }
    // Something is taken away: Enter and the space bar are Cancel until somebody goes to the red button.
    if (m_cancel->isDefault() && (!focusWidget() || focusWidget() == m_ok)) m_cancel->setFocus(Qt::OtherFocusReason);
    // A window with fields has room for the line that says what's wrong with them from the start: nothing above it moves.
    if (!m_under && findChild<QLineEdit*>()) {
        QSizePolicy stays = m_error->sizePolicy();
        stays.setRetainSizeWhenHidden(true);
        m_error->setSizePolicy(stays);
        m_error->setMinimumHeight(m_error->fontMetrics().lineSpacing());
    }
    // As high as its wrapped text needs at this width; Qt's own guess is for a narrower one and leaves gaps.
    if (layout()->hasHeightForWidth()) resize(width(), layout()->totalHeightForWidth(width()));
    QDialog::showEvent(e);
}

void AskDialog::keyPressEvent(QKeyEvent* e)
{
    // Enter while something is missing: it says what, instead of nothing at all.
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !m_ready && !m_busy && m_under && !m_why.isEmpty() && m_ok->isDefault()) return setHint(m_under, m_why, true);
    QDialog::keyPressEvent(e);
}

void AskDialog::setReady(bool ready, const QString& why)
{
    m_ready = ready;
    m_why = ready ? QString() : why;
    m_ok->setEnabled(ready && !m_busy);
    m_ok->setToolTip(m_why);
}

void AskDialog::showBusy(bool on)
{
    m_busy = on;
    if (on) m_focus = focusWidget();       // the button is greyed out meanwhile and loses the focus
    m_ok->setEnabled(m_ready && !on);
    if (!on && m_focus) m_focus->setFocus();
    m_doing->setText(on ? m_busyText : m_footText);
    if (on && m_error->isVisible()) {      // its room stays, so nothing moves when there is another one
        m_error->setMinimumHeight(m_error->height());
        m_error->clear();
    }
}

void AskDialog::setFoot(const QString& text)
{
    m_footText = text;
    if (!m_busy) m_doing->setText(text);
}

void AskDialog::hint(const QString& text)
{
    if (m_busy) return;
    if (!text.isEmpty()) return showProblem(text);
    if (m_under) setHint(m_under, QString());
    m_error->hide();
}

void AskDialog::showProblem(const QString& text)
{
    if (m_under) return setHint(m_under, text, true);
    m_error->setText(text);
    m_error->show();                       // (the window grows by it: BaseStyle)
}

void AskDialog::onlyClose()
{
    m_ok->hide();
    m_ok->setDefault(false);
    m_cancel->setText(QStringLiteral("Close"));
    m_cancel->setDefault(true);
}

void AskDialog::accept()
{
    if (m_busy || !m_ready) return;
    if (!m_work) return QDialog::accept();
    showBusy(true);
    QPointer<AskDialog> self(this);
    m_work([self](bool ok, const QString& text) {
        if (!self) return;   // closed meanwhile: what was asked for is done or not, the page shows which
        if (ok) {
            self->m_busy = false;
            emit self->worked(text);
            self->QDialog::accept();
            return;
        }
        self->showBusy(false);
        if (text == notWanted()) return;
        self->showProblem(text.isEmpty() ? QStringLiteral("That didn't work.") : text);
    });
}

// ---------------------------------------------------------------------------------------------------------------

DaysBox::DaysBox(const QString& title, const QList<int>& usual, int most, int now, QWidget* parent) : QComboBox(parent), m_title(title), m_usual(usual), m_most(most)
{
    setDays(now);
    connect(this, &QComboBox::activated, this, [this](int i) {
        const int n = itemData(i).toInt();
        if (n > 0) return take(n);
        setDays(m_days);                   // as it was, until a number is typed
        AskDialog* d = tsdialogs::line(m_title, QStringLiteral("Days"), QString::number(m_days), QStringLiteral("Set"),
                                       [this](const QString& t) {
                                           bool ok = false;
                                           const int n = t.toInt(&ok);
                                           return ok && n >= 1 && n <= m_most ? QString() : QStringLiteral("Type a number from 1 to %1.").arg(m_most);
                                       },
                                       [this](const QString& t, Tailnet::Done done) {
                                           done(true, t);
                                           take(t.toInt());
                                       }, window(), QStringLiteral("From 1 to %1.").arg(m_most));
        d->open();
    });
}

void DaysBox::setDays(int days)
{
    m_days = qBound(1, days, m_most);
    QList<int> all = m_usual;
    if (!all.contains(m_days)) all << m_days;
    std::sort(all.begin(), all.end());
    const QSignalBlocker quiet(this);
    clear();
    for (const int n : std::as_const(all)) addItem(core::fmt::countOf(n, QStringLiteral("Day"), QStringLiteral("Days")), n);
    insertSeparator(count());
    addItem(QStringLiteral("Other…"), 0);
    setCurrentIndex(findData(m_days));
}

void DaysBox::take(int days)
{
    if (days == m_days) return;
    setDays(days);
    emit picked(m_days);
}

namespace tsdialogs {

namespace {

// One of several, as high as the highest is at this width (Qt's own is as high as it would be if it were narrow: a hole).
class Pages : public QStackedWidget {
public:
    QSize sizeHint() const override { return minimumSizeHint(); }
};

// How a key is made on the website, step by step. The first step is the button that opens the page.
QWidget* stepsOf(const core::ts::KeyKind& k, const std::function<void()>& opened)
{
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 8);
    v->setSpacing(10);
    v->addWidget(words(k.about, true));
    auto* g = new QGridLayout;
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(6);
    g->setColumnStretch(1, 1);
    const auto number = [g](int row, Qt::Alignment to) {
        QLabel* n = words(QStringLiteral("%1.").arg(row + 1), true);
        n->setWordWrap(false);
        g->addWidget(n, row, 0, Qt::AlignRight | to);
    };
    auto* open = new QPushButton(k.button);
    open->setToolTip(QStringLiteral("On Tailscale's website, in the browser."));
    number(0, Qt::AlignVCenter);
    g->addWidget(open, 0, 1, Qt::AlignLeft);
    QObject::connect(open, &QPushButton::clicked, w, [page = k.page, opened] {
        QDesktopServices::openUrl(QUrl(Tailnet::page(page)));
        opened();
    });
    for (int i = 1; i < k.steps.size(); ++i) {
        number(i, Qt::AlignTop);
        g->addWidget(words(k.steps.at(i)), i, 1);
    }
    v->addLayout(g);
    v->addStretch();
    return w;
}

// Where a machine or a service is reached by its name: "media.tail1.ts.net".
QString suffixOf(const Tailnet& net)
{
    if (!net.here().suffix.isEmpty()) return net.here().suffix;
    for (const core::ts::Machine& m : net.machines())
        if (!m.external && m.dnsName.contains(QLatin1Char('.'))) return m.dnsName.section(QLatin1Char('.'), 1);
    return {};
}

}  // namespace

AskDialog* key(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Connect With a Key"), QStringLiteral("Connect"), parent);
    d->say(QStringLiteral("With a key from Tailscale's website, this page shows and does what the website can. The key is made once."));
    QFormLayout* f = d->form();
    auto* choice = new QComboBox;
    auto* e = new QLineEdit;
    auto* kinds = new Pages;               // as high as the longer one: nothing moves when the other is chosen
    for (const core::ts::KeyKind& k : core::ts::keyKinds()) {
        choice->addItem(k.title);
        kinds->addWidget(stepsOf(k, [e] { e->setFocus(); }));
    }
    f->addRow(QStringLiteral("The Key May"), choice);
    f->addRow(QString(), kinds);
    e->setEchoMode(QLineEdit::Password);
    e->setPlaceholderText(QStringLiteral("Paste it here"));
    QLabel* under = d->row(f, QStringLiteral("Key"), e, QString(), 2);
    d->say(QStringLiteral("The key is kept in %1 and sent only to api.tailscale.com. It can be taken back at any time, on the page of the website where it was made.").arg(secrets::where()), true);
    auto check = [=] {
        AskDialog::setHint(under, QStringLiteral("It starts with “%1”.").arg(core::ts::keyKinds().at(choice->currentIndex()).begins));
        d->setReady(!e->text().trimmed().isEmpty(), QStringLiteral("Paste the key first."));
    };
    QObject::connect(choice, &QComboBox::currentIndexChanged, d, [=](int i) {
        kinds->setCurrentIndex(i);
        check();
    });
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    e->setFocus();
    d->setWork([&net, e](Tailnet::Done done) { net.tryKey(e->text(), done); });
    d->setMinimumWidth(580);
    return d;
}

AskDialog* rename(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Rename"), QStringLiteral("Rename"), parent);
    auto* e = new QLineEdit(m.name);
    e->setMaxLength(100);
    QLabel* under = d->over(QStringLiteral("New Name"), e);
    const QString end = m.dnsName.section(QLatin1Char('.'), 1);
    d->say(QStringLiteral("The name changes in the whole network at once. Links with the old name stop working; the address stays."), true);
    auto check = [=, &net] {
        const QString n = e->text().trimmed();
        QString bad = core::ts::nameProblem(n);
        if (bad.isEmpty())
            for (const core::ts::Machine& one : net.machines())
                if (one.key() != m.key() && !one.external && one.name.compare(n, Qt::CaseInsensitive) == 0) bad = QStringLiteral("Another machine has this name already.");
        d->setReady(bad.isEmpty() && n != m.name, bad.isEmpty() ? QStringLiteral("That's its name already.") : bad);
        if (!bad.isEmpty()) AskDialog::setHint(under, bad, !n.isEmpty());
        else AskDialog::setHint(under, end.isEmpty() ? QString() : QStringLiteral("Reached as %1.%2").arg(n.toLower(), end));
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([&net, e, id = m.id](Tailnet::Done done) { net.renameMachine(id, e->text().trimmed(), done); });
    return d;
}

AskDialog* routes(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Routes of %1").arg(m.name), QStringLiteral("Save"), parent);
    QList<QCheckBox*> boxes;
    const QStringList all = core::ts::routesOffered(m);
    if (!all.isEmpty()) d->say(QStringLiteral("Networks your other machines reach through it:"));
    for (const QString& r : all) {
        auto* b = new QCheckBox(m.advertisedRoutes.contains(r) ? r : r + QStringLiteral(" (not offered by the machine now)"));
        b->setProperty("route", r);
        b->setChecked(m.enabledRoutes.contains(r));
        d->body()->addWidget(b);
        boxes << b;
    }
    auto* exit = new QCheckBox(QStringLiteral("Use as Exit Node"));
    exit->setChecked(m.isExitNode());
    exit->setEnabled(m.offersExitNode() || m.isExitNode());
    d->body()->addWidget(exit);
    if (exit->isEnabled()) {
        d->say(QStringLiteral("As an exit node, your other machines may send all of their internet traffic through it."), true);
    } else {
        d->say(QStringLiteral("It doesn't offer to be an exit node yet. To offer it, on that machine:"), true);
        d->command(QStringLiteral("tailscale set --advertise-exit-node"));
    }
    if (all.isEmpty()) {
        d->say(QStringLiteral("It offers no networks yet. To offer one, on that machine, with the network's own address:"), true);
        d->command(QStringLiteral("tailscale set --advertise-routes=192.168.1.0/24"));
    }
    const auto chosen = [boxes, exit] {
        QList<bool> on{exit->isChecked()};
        for (const QCheckBox* b : boxes) on << b->isChecked();
        return on;
    };
    const auto check = [d, exit, chosen, was = chosen(), some = !all.isEmpty()] {
        const bool offers = some || exit->isEnabled();
        d->setReady(offers && chosen() != was, offers ? QStringLiteral("Nothing was changed.") : QStringLiteral("The machine offers nothing to allow."));
    };
    for (const QCheckBox* b : boxes + QList<QCheckBox*>{exit}) QObject::connect(b, &QCheckBox::toggled, d, check);
    check();
    d->setWork([&net, boxes, exit, m](Tailnet::Done done) {
        QStringList on;
        for (QCheckBox* b : boxes)
            if (b->isChecked()) on << b->property("route").toString();
        if (exit->isChecked()) on << core::ts::kExitV4 << core::ts::kExitV6;
        net.setRoutes(m.id, on, done);
    });
    return d;
}

AskDialog* tags(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Tags of %1").arg(m.name), QStringLiteral("Save"), parent);
    auto* e = new QLineEdit(core::ts::withoutPrefix(m.tags, "tag:"));
    e->setPlaceholderText(QStringLiteral("server, media"));
    const QString hint = QStringLiteral("A comma between two of them.");
    QLabel* under = d->row(d->form(), QStringLiteral("Tags"), e, hint);
    d->say(QStringLiteral("The access rules then look at the machine's tags instead of who signed it in, and its sign-in never ends. A tag has to be in the access rules first, "
                          "under tagOwners. To take all tags off again, sign in on the machine anew."), true);
    auto check = [=] {
        const QStringList t = core::ts::tagList(e->text());
        const QString bad = t.isEmpty() ? QStringLiteral("Type at least one tag.") : core::ts::tagProblem(t);
        d->setReady(bad.isEmpty() && t != m.tags, bad.isEmpty() ? QStringLiteral("Those are its tags already.") : bad);
        AskDialog::setHint(under, t.isEmpty() || bad.isEmpty() ? hint : bad, !t.isEmpty() && !bad.isEmpty());
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([&net, e, id = m.id](Tailnet::Done done) { net.setTags(id, core::ts::tagList(e->text()), done); });
    return d;
}

AskDialog* address(Tailnet& net, const core::ts::Machine& m, QWidget* parent, const QString& server)
{
    auto* d = new AskDialog(QStringLiteral("Address of %1").arg(m.name), QStringLiteral("Change"), parent);
    auto* e = new QLineEdit(m.ip);
    e->setPlaceholderText(QStringLiteral("100.101.102.103"));
    const QString hint = QStringLiteral("Between 100.64.0.0 and 100.127.255.255.");
    QLabel* under = d->row(d->form(), QStringLiteral("IPv4 Address"), e, hint);
    d->say(QStringLiteral("Everything connected to it now is cut off, and whatever has the old address needs the new one.")
               + (server.isEmpty() ? QString() : QStringLiteral(" %1 gets it in " APP_NAME " automatically.").arg(server)), true);
    auto check = [=, &net] {
        const QString a = e->text().trimmed();
        QString bad = core::ts::addressProblem(a);
        if (bad.isEmpty())
            for (const core::ts::Machine& one : net.machines())
                if (one.key() != m.key() && one.ip == a) bad = QStringLiteral("%1 has this address already.").arg(one.name);
        d->setReady(bad.isEmpty() && a != m.ip, bad.isEmpty() ? QStringLiteral("That's its address already.") : bad);
        AskDialog::setHint(under, a.isEmpty() || bad.isEmpty() ? hint : bad, !a.isEmpty() && !bad.isEmpty());
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setMinimumWidth(480);
    d->setWork([&net, e, id = m.id](Tailnet::Done done) {
        const QString a = e->text().trimmed();
        net.setAddress(id, a, [done, a](bool ok, const QString& text) { done(ok, ok ? a : text); });
    });
    return d;
}

AskDialog* share(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Share %1").arg(m.name), QStringLiteral("Make the Link"), parent);
    d->say(QStringLiteral("Makes a link for one person. Whoever opens it can reach %1 from their own Tailscale network, and nothing else of yours. The link works once.").arg(m.name));
    auto* exit = new QCheckBox(QStringLiteral("Also as an Exit Node"));
    exit->setEnabled(m.isExitNode());
    if (!exit->isEnabled()) exit->setToolTip(QStringLiteral("It isn't an exit node."));
    d->body()->addWidget(exit);
    d->setWork([&net, exit, id = m.id](Tailnet::Done done) { net.shareMachine(id, exit->isChecked(), done); });
    return d;
}

AskDialog* endSignIn(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    return sure(core::ts::askEndSignIn(m, QStringLiteral("this computer")), [&net, id = m.id](Tailnet::Done done) { net.endSignIn(id, done); }, parent);
}

AskDialog* remove(Tailnet& net, const core::ts::Machine& m, const QString& server, QWidget* parent)
{
    return sure(core::ts::askRemove(m, server, QStringLiteral("this computer")), [&net, id = m.id](Tailnet::Done done) { net.removeMachine(id, done); }, parent);
}

AskDialog* sure(const core::ts::Ask& ask, std::function<void(Tailnet::Done)> work, QWidget* parent, bool danger)
{
    auto* d = new AskDialog(QStringLiteral(APP_NAME), ask.yes, parent, danger);   // (Docker asks with it, too)
    d->question(ask.title, ask.text);
    d->setWork(std::move(work));
    return d;
}

AskDialog* line(const QString& title, const QString& label, const QString& placeholder, const QString& okText,
                std::function<QString(const QString&)> problem, std::function<void(const QString&, Tailnet::Done)> work, QWidget* parent, const QString& hint)
{
    auto* d = new AskDialog(title, okText, parent);
    auto* e = new QLineEdit;
    e->setPlaceholderText(placeholder);
    QLabel* under = d->over(label, e, hint);
    auto check = [=] {
        const QString t = e->text().trimmed(), bad = problem(t);
        d->setReady(bad.isEmpty(), bad);
        AskDialog::setHint(under, t.isEmpty() || bad.isEmpty() ? hint : bad, !t.isEmpty() && !bad.isEmpty());
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([work, e](Tailnet::Done done) { work(e->text().trimmed(), done); });
    e->setFocus();                                                // what is typed goes into it at once
    return d;
}

AskDialog* service(Tailnet& net, const core::ts::Service& s, QWidget* parent)
{
    const bool fresh = s.name.isEmpty();
    auto* d = new AskDialog(fresh ? QStringLiteral("Add a Service") : QStringLiteral("Change %1").arg(s.shown()), fresh ? QStringLiteral("Add") : QStringLiteral("Save"), parent);
    QFormLayout* f = d->form();
    auto* name = new QLineEdit(QString(s.name).remove(QLatin1String("svc:")));
    name->setPlaceholderText(QStringLiteral("jellyfin"));
    auto* label = new QLineEdit(s.label);
    label->setPlaceholderText(QStringLiteral("Optional: Jellyfin"));
    label->setMaxLength(64);
    auto* ports = new QLineEdit(core::ts::withoutPrefix(s.ports, "tcp:"));
    ports->setPlaceholderText(QStringLiteral("443, 8096"));
    auto* tagged = new QLineEdit(core::ts::withoutPrefix(s.tags, "tag:"));
    tagged->setPlaceholderText(QStringLiteral("Optional: media"));
    auto* comment = new QLineEdit(s.comment);
    comment->setPlaceholderText(QStringLiteral("Optional"));
    const QString comma = QStringLiteral("A comma between two of them.");
    QLabel* underName = d->row(f, QStringLiteral("Name"), name);
    QLabel* underPorts = d->row(f, QStringLiteral("Ports"), ports, comma);
    QLabel* underTags = d->row(f, QStringLiteral("Tags"), tagged, comma);
    f->addRow(QStringLiteral("Shown As"), label);
    f->addRow(QStringLiteral("Comment"), comment);
    d->say(QStringLiteral("Then, on the machine that runs it:"), true);
    auto* command = new CommandLine(QString());
    d->body()->addWidget(command);
    auto check = [=, &net] {
        const QString n = name->text().trimmed(), end = suffixOf(net);
        const QString badName = core::ts::serviceNameProblem(n, s.name, net.services()), badPorts = core::ts::portProblem(ports->text()), badTags = core::ts::tagProblem(core::ts::tagList(tagged->text()));
        d->setReady(badName.isEmpty() && badPorts.isEmpty() && badTags.isEmpty(), !badName.isEmpty() ? badName : !badPorts.isEmpty() ? badPorts : badTags);
        const bool wrongName = !n.isEmpty() && !badName.isEmpty(), wrongPorts = !ports->text().trimmed().isEmpty() && !badPorts.isEmpty();
        AskDialog::setHint(underName, wrongName ? badName : QStringLiteral("Reached as %1").arg((n.isEmpty() ? name->placeholderText() : n.toLower()) + (end.isEmpty() ? QString() : QLatin1Char('.') + end)), wrongName);
        AskDialog::setHint(underPorts, wrongPorts ? badPorts : comma, wrongPorts);
        AskDialog::setHint(underTags, badTags.isEmpty() ? comma : badTags, !badTags.isEmpty());
        command->setCommand(QStringLiteral("tailscale serve --service=svc:%1 %2").arg(badName.isEmpty() ? n.toLower() : name->placeholderText(),
                                                                                        core::ts::portList(ports->text()).value(0, QStringLiteral("tcp:443")).mid(4)));
    };
    for (QLineEdit* e : {name, ports, tagged}) QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setMinimumWidth(500);
    d->setWork([=, &net](Tailnet::Done done) {
        core::ts::Service n = s;
        n.name = QStringLiteral("svc:") + name->text().trimmed().toLower();
        n.label = label->text().trimmed();
        n.ports = core::ts::portList(ports->text());
        n.tags = core::ts::tagList(tagged->text());
        n.comment = comment->text().trimmed();
        net.saveService(s.name, n, done);
    });
    return d;
}

AskDialog* invite(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Invite Someone"), QStringLiteral("Invite"), parent);
    QFormLayout* f = d->form();
    auto* mail = new QLineEdit;
    mail->setPlaceholderText(QStringLiteral("Optional: name@example.com"));
    auto* role = new QComboBox;
    for (const auto& r : core::ts::roles())
        if (r.first != QLatin1String("owner")) role->addItem(r.second, r.first);
    const QString hint = QStringLiteral("Tailscale sends the invite there. Without one, you get a link to pass on.");
    QLabel* under = d->row(f, QStringLiteral("Email"), mail, hint);
    f->addRow(QStringLiteral("Role"), role);
    d->say(QStringLiteral("They join your network with their own sign-in, and reach what the access rules allow. For one machine only, share that machine instead."), true);
    auto check = [=, &net] {
        const QString t = mail->text().trimmed();
        QString bad;
        if (!t.isEmpty() && (!t.contains(QLatin1Char('@')) || t.contains(QLatin1Char(' ')) || t.endsWith(QLatin1Char('@')))) bad = QStringLiteral("That isn't an email address.");
        for (const core::ts::User& u : net.users())
            if (!t.isEmpty() && u.login.compare(t, Qt::CaseInsensitive) == 0) bad = QStringLiteral("%1 is in the network already.").arg(u.shown());
        for (const core::ts::Invite& i : net.invites())
            if (!t.isEmpty() && i.email.compare(t, Qt::CaseInsensitive) == 0) bad = QStringLiteral("Invited already. The menu of the row in the list has the link.");
        d->setReady(bad.isEmpty(), bad);
        AskDialog::setHint(under, bad.isEmpty() ? hint : bad, !bad.isEmpty());
    };
    QObject::connect(mail, &QLineEdit::textChanged, d, check);
    d->setMinimumWidth(480);
    d->setWork([=, &net](Tailnet::Done done) { net.inviteUser(mail->text().trimmed(), role->currentData().toString(), done); });
    return d;
}

AskDialog* authKey(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Make an Auth Key"), QStringLiteral("Make the Key"), parent);
    d->say(QStringLiteral("Signs a machine in without a browser. Whoever has the key can add a machine to the network while it works."));
    QFormLayout* f = d->form();
    auto* what = new QLineEdit;
    what->setPlaceholderText(QStringLiteral("Optional: what it's for"));
    what->setMaxLength(50);
    auto* days = new DaysBox(QStringLiteral("The Key Works For"), {1, 7, 30, 90}, 90, 1);
    auto* tagged = new QLineEdit;
    tagged->setPlaceholderText(net.isPersonal() ? QStringLiteral("Optional: server") : QStringLiteral("server"));
    const QString hint = QStringLiteral("For the machines it signs in. A comma between two of them.");
    f->addRow(QStringLiteral("Description"), what);
    f->addRow(QStringLiteral("Works For"), days);
    QLabel* under = d->row(f, QStringLiteral("Tags"), tagged, hint);
    auto* again = new QCheckBox(QStringLiteral("Works More Than Once"));
    auto* brief = new QCheckBox(QStringLiteral("Its Machines Are Removed When They Go Offline"));
    auto* ready = new QCheckBox(QStringLiteral("Its Machines Need No Approval"));
    ready->setChecked(true);
    for (QCheckBox* b : {again, brief, ready}) d->body()->addWidget(b);
    auto check = [=] {
        const QString bad = core::ts::tagProblem(core::ts::tagList(tagged->text()));
        d->setReady(bad.isEmpty(), bad);
        AskDialog::setHint(under, bad.isEmpty() ? hint : bad, !bad.isEmpty());
    };
    QObject::connect(tagged, &QLineEdit::textChanged, d, check);
    QObject::connect(what, &QLineEdit::textChanged, what, [what](const QString& t) {
        what->setToolTip(t.size() >= 50 ? QStringLiteral("Tailscale takes 50 letters at most.") : QString());
    });
    d->setWork([=, &net](Tailnet::Done done) {
        net.makeAuthKey(what->text().trimmed(), days->days(), again->isChecked(), brief->isChecked(), ready->isChecked(), core::ts::tagList(tagged->text()), done);
    });
    return d;
}

AskDialog* webhook(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Add a Webhook"), QStringLiteral("Add"), parent);
    d->say(QStringLiteral("Tailscale sends a message to this address when something happens in the network."));
    QFormLayout* f = d->form();
    auto* url = new QLineEdit;
    url->setPlaceholderText(QStringLiteral("https://example.org/hook"));
    auto* kind = new QComboBox;
    for (const auto& k : core::ts::webhookKinds()) kind->addItem(k.second, k.first);
    const QString hint = QStringLiteral("Discord, Slack or the program gives it to you.");
    QLabel* under = d->row(f, QStringLiteral("Address"), url, hint);
    f->addRow(QStringLiteral("Receiver"), kind);
    auto* boxesOf = new QVBoxLayout;
    boxesOf->setSpacing(6);
    QList<QCheckBox*> boxes;
    for (const core::ts::EventGroup& g : core::ts::eventGroups()) {
        auto* b = new QCheckBox(g.title);
        b->setChecked(g.usual);
        boxesOf->addWidget(b);
        boxes << b;
    }
    f->addRow(QStringLiteral("Messages About"), boxesOf);
    auto check = [=] {
        const QString t = url->text().trimmed(), bad = core::ts::webhookProblem(t);
        bool any = false;
        for (QCheckBox* b : boxes) any = any || b->isChecked();
        d->setReady(bad.isEmpty() && any, bad.isEmpty() ? QStringLiteral("Tick what the messages are about.") : bad);
        const QString say = !t.isEmpty() && !bad.isEmpty() ? bad : !any ? QStringLiteral("Tick what the messages are about.") : QString();
        AskDialog::setHint(under, say.isEmpty() ? hint : say, !say.isEmpty());
    };
    QObject::connect(url, &QLineEdit::textChanged, d, check);
    for (QCheckBox* b : boxes) QObject::connect(b, &QCheckBox::toggled, d, check);
    check();
    d->setMinimumWidth(480);
    d->setWork([=, &net](Tailnet::Done done) {
        QStringList events;
        for (int i = 0; i < boxes.size(); ++i)
            if (boxes.at(i)->isChecked()) events << core::ts::eventGroups().at(i).events;
        net.addWebhook(url->text().trimmed(), kind->currentData().toString(), events, done);
    });
    return d;
}

QDialog* once(const QString& title, const QString& text, const QString& secret, QWidget* parent, const QString& command, bool shownOnce)
{
    auto* d = new ShowDialog(title, 520, parent);
    d->v->addWidget(words(text));
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* e = new QLineEdit(secret);
    e->setReadOnly(true);
    e->setCursorPosition(0);
    auto* copy = new QPushButton(QStringLiteral("Copy"));
    copy->setObjectName(QStringLiteral("primary"));
    copy->setDefault(true);
    row->addWidget(e, 1);
    row->addWidget(copy);
    d->v->addLayout(row);
    QObject::connect(copy, &QPushButton::clicked, d, [d, secret] { d->copy(secret); });
    if (!command.isEmpty()) {
        d->v->addWidget(words(QStringLiteral("On the new machine:"), true));
        d->v->addWidget(new CommandLine(command.arg(secret)));
    }
    if (shownOnce) d->ask = QStringLiteral("It's shown only this once: nobody can read it again.");
    d->v->addLayout(d->foot);
    copy->setFocus();
    return d;
}

QDialog* details(const core::ts::Machine& m, const QString& server, QWidget* parent)
{
    auto* d = new ShowDialog(QStringLiteral("Details of %1").arg(m.name), 480, parent);
    QFormLayout* f = newForm();
    QStringList text;
    for (const auto& one : core::ts::facts(m, server.isEmpty() ? QString() : QStringLiteral("%1 in " APP_NAME).arg(server), true)) {
        auto* k = new QLabel(one.first);
        k->setObjectName(QStringLiteral("muted"));
        QLabel* l = words(one.second);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (one.first == QLatin1String("Status") && m.online) l->setProperty("tone", QStringLiteral("ok"));
        if (one.first.startsWith(QLatin1String("Sign-In End")) && (m.expired() || m.expiresSoon())) l->setProperty("tone", QStringLiteral("warn"));
        f->addRow(k, l);
        text << one.first + QStringLiteral(": ") + one.second;
    }
    d->v->addLayout(f);
    QPushButton* copy = d->box->addButton(QStringLiteral("Copy All"), QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, d, [d, text] { d->copy(text.join(QLatin1Char('\n'))); });
    d->v->addLayout(d->foot);
    return d;
}

}  // namespace tsdialogs
