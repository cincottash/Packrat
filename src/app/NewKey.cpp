#include "NewKey.h"

#include "Asks.h"
#include "FileIcons.h"
#include "ReadOnly.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

QLabel* words(const QString& text, const char* name = nullptr)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (name) l->setObjectName(QString::fromLatin1(name));
    return l;
}

QString named(const core::SshProfile& p) { return p.name.isEmpty() ? p.address() : p.name; }

}  // namespace

NewKeyDialog::NewKeyDialog(const core::SshProfile& p, const core::SshRoute& route, const QString& before, const QString& now, QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Another Key"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* sign = new QLabel;
    sign->setPixmap(icons::pixmap(QStringLiteral("alert"), ReadOnly::color(), 24, devicePixelRatioF()));
    auto* title = words(QStringLiteral("%1 shows another key than before.").arg(named(p)));
    title->setProperty("heading", true);
    head->addWidget(sign, 0, Qt::AlignVCenter);
    head->addWidget(title, 1);
    v->addLayout(head);
    v->addWidget(words(QStringLiteral("That is normal after the server was set up anew. If you didn't do that, somebody may be in between: don't go on.")));
    // (Tailscale's addresses are nobody else's.)
    if (!route.tailscale) v->addWidget(words(QStringLiteral("Away from home, another machine can have the address %1 too. Don't go on then either.").arg(route.host), "muted"));

    v->addSpacing(4);
    v->addWidget(words(QStringLiteral("Fingerprints at %1").arg(route.host), "muted"));
    auto* box = new QFrame;
    box->setObjectName(QStringLiteral("guideCode"));
    auto* g = new QGridLayout(box);
    g->setContentsMargins(12, 10, 12, 10);
    g->setHorizontalSpacing(16);
    g->setVerticalSpacing(8);
    const auto print = [&](int row, const QString& name, const QString& value, const char* tone) {
        auto* l = new QLabel(value.isEmpty() ? QStringLiteral("Not known") : value);
        l->setTextFormat(Qt::PlainText);
        l->setObjectName(QStringLiteral("guideCommand"));
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (tone) l->setProperty("tone", QString::fromLatin1(tone));
        g->addWidget(words(name, "muted"), row, 0);
        g->addWidget(l, row, 1);
    };
    print(0, QStringLiteral("Before"), before, nullptr);
    print(1, QStringLiteral("Now"), now, "warn");
    g->setColumnStretch(1, 1);
    v->addWidget(box);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* trust = new QPushButton(QStringLiteral("Trust the New Key…"));
    trust->setAutoDefault(false);
    trust->setToolTip(QStringLiteral("Asks once more. The old key stays until the sign-in with the new one has worked."));
    auto* back = new QPushButton(QStringLiteral("Don't Connect"));
    back->setObjectName(QStringLiteral("primary"));
    back->setDefault(true);
    row->addWidget(trust);
    row->addStretch(1);
    row->addWidget(back);
    v->addSpacing(6);
    v->addLayout(row);
    connect(back, &QPushButton::clicked, this, &QDialog::reject);
    connect(trust, &QPushButton::clicked, this, [this, server = named(p), host = route.host] {             // (the key itself is in the window behind: a message box would cut it off)
        const bool yes = asks::sure(this, {.text = QStringLiteral("From now on, %1 is trusted at %2 with the new key.").arg(server, host),
                                           .more = QStringLiteral("If somebody is in between, they can read everything this PC sends there, passwords too."),
                                           .yes = QStringLiteral("Trust and Connect"),
                                           .harm = true,
                                           .title = QStringLiteral("Trust the New Key?")});
        if (yes) accept();
    });
    back->setFocus();
    ensurePolished();
    const int wide = qMax(540, sizeHint().width());
    resize(wide, v->totalHeightForWidth(wide));
}

bool askNewKey(QWidget* parent, core::SshProfile* p, const core::SshRoute& route, const QString& before, const QString& now)
{
    if (now.isEmpty() || route.host.isEmpty()) return false;          // (nothing that a yes could be tied to)
    QPointer<NewKeyDialog> d(new NewKeyDialog(*p, route, before, now, parent));
    const bool yes = d->exec() == QDialog::Accepted;
    if (d) d->deleteLater();
    if (!yes) return false;
    p->newKeyAt = route.host;
    p->newKey = now;
    return true;
}
