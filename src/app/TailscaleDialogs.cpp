#include "TailscaleDialogs.h"

#include "Net.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

AskDialog::AskDialog(const QString& title, const QString& okText, QWidget* parent, bool danger) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    auto* v = new QVBoxLayout(this);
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
    auto* buttons = new QDialogButtonBox;
    m_ok = buttons->addButton(okText, QDialogButtonBox::AcceptRole);
    m_cancel = buttons->addButton(QDialogButtonBox::Cancel);
    m_ok->setObjectName(danger ? QStringLiteral("record") : QStringLiteral("primary"));
    m_ok->setDefault(!danger);
    m_ok->setAutoDefault(!danger);
    m_cancel->setAutoDefault(danger);      // or Enter would mean Cancel once the focus was on it
    if (danger) m_cancel->setDefault(true);
    v->addWidget(buttons);
    connect(m_ok, &QPushButton::clicked, this, &AskDialog::accept);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    setMinimumWidth(440);
}

QLabel* AskDialog::say(const QString& text, bool muted)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (muted) l->setObjectName(QStringLiteral("muted"));
    m_body->addWidget(l);
    return l;
}

void AskDialog::showEvent(QShowEvent* e)
{
    // As high as its wrapped text needs at this width; Qt's own guess is for a narrower one and leaves gaps.
    if (layout()->hasHeightForWidth()) resize(width(), layout()->totalHeightForWidth(width()));
    QDialog::showEvent(e);
}

void AskDialog::setReady(bool ready, const QString& why)
{
    m_ready = ready;
    m_ok->setEnabled(ready && !m_busy);
    m_ok->setToolTip(ready ? QString() : why);
}

void AskDialog::hint(const QString& text)
{
    if (m_busy) return;
    m_error->setProperty("tone", QStringLiteral("err"));
    m_error->setText(text);
    m_error->setVisible(!text.isEmpty());
    m_error->style()->unpolish(m_error);
    m_error->style()->polish(m_error);
}

void AskDialog::showBusy(bool on)
{
    m_busy = on;
    if (on) m_focus = focusWidget();       // the button is greyed out meanwhile and loses the focus
    m_ok->setEnabled(m_ready && !on);
    if (!on && m_focus) m_focus->setFocus();
    if (on) {
        m_error->setProperty("tone", QString());
        m_error->setText(m_busyText);
        m_error->show();
    }
    m_error->style()->unpolish(m_error);
    m_error->style()->polish(m_error);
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
        self->m_error->setProperty("tone", QStringLiteral("err"));
        self->m_error->setText(text.isEmpty() ? QStringLiteral("That didn't work.") : text);
        self->showBusy(false);
        self->m_error->show();
        self->adjustSize();
    });
}

namespace tsdialogs {

namespace {

QLineEdit* field(QVBoxLayout* v, const QString& label, const QString& text, const QString& placeholder)
{
    auto* f = new QFormLayout;
    auto* e = new QLineEdit(text);
    e->setPlaceholderText(placeholder);
    f->addRow(label, e);
    v->addLayout(f);
    return e;
}

}  // namespace

AskDialog* key(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Connect to Tailscale"), QStringLiteral("Connect"), parent);
    d->say(QStringLiteral("Once, with a key you make on Tailscale's website. With it, this page shows and does what the website can."));
    auto* choice = new QComboBox;
    for (const core::ts::KeyKind& k : core::ts::keyKinds()) choice->addItem(k.title);
    auto* f = new QFormLayout;
    f->addRow(QStringLiteral("The Key May"), choice);
    d->body()->addLayout(f);
    auto* about = d->say(QString(), true);
    auto* steps = d->say(QString());
    auto* open = new QPushButton;
    auto* row = new QHBoxLayout;
    row->addWidget(open);
    row->addStretch();
    d->body()->addLayout(row);
    QLineEdit* e = field(d->body(), QStringLiteral("Key"), QString(), QStringLiteral("Paste it here"));
    e->setEchoMode(QLineEdit::Password);
    d->say(QStringLiteral("The key is kept in %1 and sent only to api.tailscale.com. You can take it back on the same page of the website at any time.").arg(secrets::where()), true);
    auto show = [=] {
        const core::ts::KeyKind& k = core::ts::keyKinds().at(choice->currentIndex());
        about->setText(k.about);
        QString list;
        for (int i = 0; i < k.steps.size(); ++i) list += QStringLiteral("%1%2. %3").arg(i ? QStringLiteral("\n") : QString()).arg(i + 1).arg(k.steps.at(i));
        steps->setText(list);
        open->setText(k.button);
    };
    QObject::connect(choice, &QComboBox::currentIndexChanged, d, show);
    show();
    QObject::connect(open, &QPushButton::clicked, d, [choice, e] {
        QDesktopServices::openUrl(QUrl(Tailnet::page(core::ts::keyKinds().at(choice->currentIndex()).page)));
        e->setFocus();
    });
    auto check = [d, e] { d->setReady(!e->text().trimmed().isEmpty(), QStringLiteral("Paste the key first.")); };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([&net, e](Tailnet::Done done) { net.tryKey(e->text(), done); });
    d->resize(520, d->sizeHint().height());
    return d;
}

AskDialog* rename(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Rename %1").arg(m.name), QStringLiteral("Rename"), parent);
    QLineEdit* e = field(d->body(), QStringLiteral("Name"), m.name, QString());
    e->selectAll();
    const QString end = m.dnsName.section(QLatin1Char('.'), 1);
    QLabel* full = d->say(QString(), true);
    d->say(QStringLiteral("The name changes in the whole network at once. Links with the old name stop working; the address stays."), true);
    auto check = [=] {
        const QString n = e->text().trimmed(), bad = core::ts::nameProblem(n);
        d->setReady(bad.isEmpty() && n != m.name, bad.isEmpty() ? QStringLiteral("That's its name already.") : bad);
        full->setText(!bad.isEmpty() ? bad : end.isEmpty() ? n.toLower() : QStringLiteral("Reached as %1.%2").arg(n.toLower(), end));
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
    d->say(exit->isEnabled() ? QStringLiteral("As an exit node, your other machines may send all of their internet traffic through it.")
                             : QStringLiteral("It doesn't offer to be an exit node. On the machine: tailscale set --advertise-exit-node"), true);
    if (all.isEmpty()) d->say(QStringLiteral("It offers no networks. On the machine: tailscale set --advertise-routes=192.168.1.0/24"), true);
    d->setReady(!all.isEmpty() || exit->isEnabled(), QStringLiteral("The machine offers nothing to allow."));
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
    QLineEdit* e = field(d->body(), QStringLiteral("Tags"), core::ts::withoutPrefix(m.tags, "tag:"), QStringLiteral("server, media"));
    d->say(QStringLiteral("A tagged machine belongs to its tags instead of to you: the access rules for the tag count, and its sign-in never ends. Each tag has to be "
                          "in the access rules first, under tagOwners. A machine can't go back to having no tags here: sign in on it again for that."), true);
    auto check = [=] {
        const QStringList t = core::ts::tagList(e->text());
        const QString bad = t.isEmpty() ? QStringLiteral("Type at least one tag.") : core::ts::tagProblem(t);
        d->setReady(bad.isEmpty() && t != m.tags, bad.isEmpty() ? QStringLiteral("Those are its tags already.") : bad);
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([&net, e, id = m.id](Tailnet::Done done) { net.setTags(id, core::ts::tagList(e->text()), done); });
    return d;
}

AskDialog* address(Tailnet& net, const core::ts::Machine& m, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Address of %1").arg(m.name), QStringLiteral("Change"), parent);
    QLineEdit* e = field(d->body(), QStringLiteral("IPv4 Address"), m.ip, QStringLiteral("100.101.102.103"));
    d->say(QStringLiteral("An address between 100.64.0.0 and 100.127.255.255 that no other machine has. Everything connected to it now is cut off, and whatever has the old "
                          "address needs the new one."), true);
    auto check = [=] {
        const QString a = e->text().trimmed(), bad = core::ts::addressProblem(a);
        d->setReady(bad.isEmpty() && a != m.ip, bad.isEmpty() ? QStringLiteral("That's its address already.") : bad);
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([&net, e, id = m.id](Tailnet::Done done) { net.setAddress(id, e->text().trimmed(), done); });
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
    auto* d = new AskDialog(ask.title, ask.yes, parent, danger);
    d->say(ask.text);
    d->setWork(std::move(work));
    return d;
}

AskDialog* line(const QString& title, const QString& label, const QString& placeholder, const QString& okText,
                std::function<QString(const QString&)> problem, std::function<void(const QString&, Tailnet::Done)> work, QWidget* parent)
{
    auto* d = new AskDialog(title, okText, parent);
    QLineEdit* e = field(d->body(), label, QString(), placeholder);
    QLabel* wrong = d->say(QString(), true);
    auto check = [=] {
        const QString t = e->text().trimmed(), bad = problem(t);
        d->setReady(bad.isEmpty(), bad);
        wrong->setText(t.isEmpty() ? QString() : bad);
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
    auto* f = new QFormLayout;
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
    f->addRow(QStringLiteral("Name"), name);
    f->addRow(QStringLiteral("Shown As"), label);
    f->addRow(QStringLiteral("Ports"), ports);
    f->addRow(QStringLiteral("Tags"), tagged);
    f->addRow(QStringLiteral("Comment"), comment);
    d->body()->addLayout(f);
    d->say(QStringLiteral("A service has a name and an address of its own, whichever machine runs it. Then, on that machine: tailscale serve --service=svc:<name> <port>"), true);
    auto check = [=, &net] {
        QString bad = core::ts::serviceNameProblem(name->text().trimmed(), s.name, net.services());
        if (bad.isEmpty()) bad = core::ts::portProblem(ports->text());
        if (bad.isEmpty()) bad = core::ts::tagProblem(core::ts::tagList(tagged->text()));
        d->setReady(bad.isEmpty(), bad);
    };
    for (QLineEdit* e : {name, ports, tagged}) QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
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
    auto* f = new QFormLayout;
    auto* mail = new QLineEdit;
    mail->setPlaceholderText(QStringLiteral("Optional: an email address"));
    auto* role = new QComboBox;
    for (const auto& r : core::ts::roles())
        if (r.first != QLatin1String("owner")) role->addItem(r.second, r.first);
    f->addRow(QStringLiteral("Email"), mail);
    f->addRow(QStringLiteral("Role"), role);
    d->body()->addLayout(f);
    d->say(QStringLiteral("They join your network with their own sign-in, and reach what the access rules allow. With no email address you get a link to pass on. To let somebody "
                          "reach one machine only, share that machine instead."), true);
    auto check = [=] {
        const QString t = mail->text().trimmed();
        d->setReady(t.isEmpty() || (t.contains(QLatin1Char('@')) && !t.contains(QLatin1Char(' '))), QStringLiteral("That isn't an email address."));
    };
    QObject::connect(mail, &QLineEdit::textChanged, d, check);
    d->setWork([=, &net](Tailnet::Done done) { net.inviteUser(mail->text().trimmed(), role->currentData().toString(), done); });
    return d;
}

AskDialog* authKey(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Make an Auth Key"), QStringLiteral("Make the Key"), parent);
    d->say(QStringLiteral("Signs a machine in without a browser: tailscale up --auth-key=<the key>"));
    auto* f = new QFormLayout;
    auto* what = new QLineEdit;
    what->setPlaceholderText(QStringLiteral("Optional: what it's for"));
    what->setMaxLength(50);
    auto* days = new QSpinBox;
    days->setRange(1, 90);
    days->setValue(1);
    days->setSuffix(QStringLiteral(" days"));
    QObject::connect(days, &QSpinBox::valueChanged, days, [days](int n) { days->setSuffix(n == 1 ? QStringLiteral(" day") : QStringLiteral(" days")); });
    days->setSuffix(QStringLiteral(" day"));
    auto* tagged = new QLineEdit;
    tagged->setPlaceholderText(net.isPersonal() ? QStringLiteral("Optional: server") : QStringLiteral("server"));
    f->addRow(QStringLiteral("Description"), what);
    f->addRow(QStringLiteral("Works For"), days);
    f->addRow(QStringLiteral("Tags"), tagged);
    d->body()->addLayout(f);
    auto* again = new QCheckBox(QStringLiteral("Works More Than Once"));
    auto* brief = new QCheckBox(QStringLiteral("Its Machines Are Removed When They Go Offline"));
    auto* ready = new QCheckBox(QStringLiteral("Its Machines Need No Approval"));
    ready->setChecked(true);
    for (QCheckBox* b : {again, brief, ready}) d->body()->addWidget(b);
    d->say(QStringLiteral("Whoever has the key can add a machine to your network while it works."), true);
    auto check = [=] {
        const QString bad = core::ts::tagProblem(core::ts::tagList(tagged->text()));
        d->setReady(bad.isEmpty(), bad);
    };
    QObject::connect(tagged, &QLineEdit::textChanged, d, check);
    d->setWork([=, &net](Tailnet::Done done) {
        net.makeAuthKey(what->text().trimmed(), days->value(), again->isChecked(), brief->isChecked(), ready->isChecked(), core::ts::tagList(tagged->text()), done);
    });
    return d;
}

AskDialog* webhook(Tailnet& net, QWidget* parent)
{
    auto* d = new AskDialog(QStringLiteral("Add a Webhook"), QStringLiteral("Add"), parent);
    d->say(QStringLiteral("Tailscale sends a message to this address when something happens in your network."));
    auto* f = new QFormLayout;
    auto* url = new QLineEdit;
    url->setPlaceholderText(QStringLiteral("https://example.org/hook"));
    auto* kind = new QComboBox;
    for (const auto& k : core::ts::webhookKinds()) kind->addItem(k.second, k.first);
    f->addRow(QStringLiteral("Address"), url);
    f->addRow(QStringLiteral("Written For"), kind);
    d->body()->addLayout(f);
    QList<QCheckBox*> boxes;
    for (const core::ts::EventGroup& g : core::ts::eventGroups()) {
        auto* b = new QCheckBox(g.title);
        b->setChecked(g.usual);
        d->body()->addWidget(b);
        boxes << b;
    }
    auto check = [=] {
        const QString bad = core::ts::webhookProblem(url->text().trimmed());
        bool any = false;
        for (QCheckBox* b : boxes) any = any || b->isChecked();
        d->setReady(bad.isEmpty() && any, bad.isEmpty() ? QStringLiteral("Tick at least one.") : bad);
    };
    QObject::connect(url, &QLineEdit::textChanged, d, check);
    for (QCheckBox* b : boxes) QObject::connect(b, &QCheckBox::toggled, d, check);
    check();
    d->setWork([=, &net](Tailnet::Done done) {
        QStringList events;
        for (int i = 0; i < boxes.size(); ++i)
            if (boxes.at(i)->isChecked()) events << core::ts::eventGroups().at(i).events;
        net.addWebhook(url->text().trimmed(), kind->currentData().toString(), events, done);
    });
    return d;
}

QDialog* once(const QString& title, const QString& text, const QString& secret, QWidget* parent)
{
    auto* d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(title);
    auto* v = new QVBoxLayout(d);
    v->setSpacing(12);
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    v->addWidget(l);
    auto* row = new QHBoxLayout;
    auto* e = new QLineEdit(secret);
    e->setReadOnly(true);
    e->setCursorPosition(0);
    auto* copy = new QPushButton(QStringLiteral("Copy"));
    copy->setObjectName(QStringLiteral("primary"));
    row->addWidget(e, 1);
    row->addWidget(copy);
    v->addLayout(row);
    QObject::connect(copy, &QPushButton::clicked, d, [copy, secret] {
        QApplication::clipboard()->setText(secret);
        copy->setText(QStringLiteral("Copied"));
    });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    v->addWidget(buttons);
    d->setMinimumWidth(520);
    return d;
}

QDialog* details(const core::ts::Machine& m, const QString& server, QWidget* parent)
{
    auto* d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(QStringLiteral("Details of %1").arg(m.name));
    auto* v = new QVBoxLayout(d);
    v->setSpacing(14);
    auto* f = new QFormLayout;
    f->setHorizontalSpacing(18);
    f->setVerticalSpacing(7);
    QStringList text;
    for (const auto& one : core::ts::facts(m, server.isEmpty() ? QString() : QStringLiteral("%1 in " APP_NAME).arg(server), true)) {
        auto* k = new QLabel(one.first);
        k->setObjectName(QStringLiteral("muted"));
        auto* l = new QLabel(one.second);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        f->addRow(k, l);
        text << one.first + QStringLiteral(": ") + one.second;
    }
    v->addLayout(f);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* copy = buttons->addButton(QStringLiteral("Copy All"), QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, d, [text] { QApplication::clipboard()->setText(text.join(QLatin1Char('\n'))); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    v->addWidget(buttons);
    d->setMinimumWidth(460);
    return d;
}

}  // namespace tsdialogs
