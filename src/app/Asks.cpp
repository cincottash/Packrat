#include "Asks.h"

#include "Net.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace asks {

namespace {

constexpr int kWide = 460;

// The window's parts: a label over a field as wide as the window, a line for what's wrong, the buttons.
struct Parts {
    QDialog* d;
    QVBoxLayout* v;
    QLabel* label;
    QLineEdit* field;
    QLabel* line;
    QPushButton* ok = nullptr;
};

Parts make(QWidget* parent, const QString& title, const QString& label, const QString& okText)
{
    Parts p;
    p.d = new QDialog(parent);
    p.d->setObjectName(QStringLiteral("ask"));             // (Themes.cpp: as the questions)
    p.d->setWindowTitle(title);
    p.v = new QVBoxLayout(p.d);
    p.v->setContentsMargins(18, 16, 18, 16);
    p.v->setSpacing(8);
    p.label = new QLabel(label);
    p.field = new QLineEdit;
    p.label->setBuddy(p.field);
    p.line = new QLabel;
    p.line->setWordWrap(true);
    p.v->addWidget(p.label);
    p.v->addWidget(p.field);
    p.v->addWidget(p.line);
    p.ok = new QPushButton(okText);
    p.ok->setObjectName(QStringLiteral("primary"));
    p.ok->setDefault(true);
    return p;
}

void finish(Parts& p)
{
    auto* buttons = new QDialogButtonBox;
    buttons->addButton(p.ok, QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, p.d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, p.d, &QDialog::reject);
    p.v->addSpacing(6);
    p.v->addWidget(buttons);
    p.d->resize(kWide, p.d->sizeHint().height());
    p.field->setFocus();
}

// bad: in the error color; otherwise a muted word.
void say(QLabel* l, const QString& text, bool bad)
{
    l->setText(text);
    l->setObjectName(bad ? QString() : QStringLiteral("muted"));
    l->setProperty("tone", bad ? QStringLiteral("err") : QString());
    l->style()->unpolish(l);
    l->style()->polish(l);
}

}  // namespace

QString nameProblem(const QString& name)
{
    if (name.contains(QLatin1Char('/'))) return QStringLiteral("A name can't have a / in it.");
    if (name == QLatin1String(".") || name == QLatin1String("..")) return QStringLiteral("That name has a meaning of its own on the server.");
    if (name.toUtf8().size() > 255) return QStringLiteral("That name is too long: 255 letters at most.");
    return QString();
}

int stemLength(const QString& name)
{
    const QString lower = name.toLower();
    for (const char* two : {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"})
        if (lower.endsWith(QLatin1String(two)) && lower.size() > int(qstrlen(two))) return int(name.size() - qstrlen(two));
    const int dot = int(name.lastIndexOf(QLatin1Char('.')));
    return dot > 0 ? dot : int(name.size());
}

std::optional<QString> name(QWidget* parent, const Name& n)
{
    Parts p = make(parent, n.title, n.label, n.okText);
    p.field->setText(n.start);
    if (n.keepEnding) p.field->setSelection(0, stemLength(n.start));
    else p.field->selectAll();
    const auto check = [p, n] {
        const QString typed = p.field->text().trimmed();
        QString bad = nameProblem(typed);
        if (bad.isEmpty() && typed != n.start.trimmed() && n.problem) bad = n.problem(typed);
        const bool same = n.changed && typed == n.start.trimmed();
        p.ok->setEnabled(!typed.isEmpty() && bad.isEmpty() && !same);
        p.ok->setToolTip(typed.isEmpty() ? QStringLiteral("Type a name first.") : same ? QStringLiteral("That's its name already.") : bad);
        say(p.line, bad.isEmpty() ? n.about : bad, !bad.isEmpty());
        p.line->setVisible(!p.line->text().isEmpty());
    };
    QObject::connect(p.field, &QLineEdit::textChanged, p.d, check);
    check();
    finish(p);
    std::optional<QString> out;
    if (p.d->exec() == QDialog::Accepted) out = p.field->text().trimmed();
    p.d->deleteLater();
    return out;
}

bool sure(QWidget* parent, const Sure& s)
{
    QMessageBox box(s.harm ? QMessageBox::Warning : QMessageBox::Question, s.title.isEmpty() ? QStringLiteral(APP_NAME) : s.title, s.text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(s.more);
    QPushButton* yes = box.addButton(s.yes, s.harm ? QMessageBox::DestructiveRole : QMessageBox::AcceptRole);
    QPushButton* no = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(s.harm ? no : yes);
    box.setEscapeButton(no);
    box.exec();
    return box.clickedButton() == yes;
}

std::optional<Typed> secret(QWidget* parent, const Secret& s)
{
    Parts p = make(parent, s.title, s.about, s.yes.isEmpty() ? QStringLiteral("Sign In") : s.yes);
    p.field->setEchoMode(QLineEdit::Password);
    p.field->setPlaceholderText(s.label);
    say(p.line, s.error, true);
    p.line->setVisible(!s.error.isEmpty());
    auto* keep = new QCheckBox(QStringLiteral("Keep It in %1").arg(secrets::where()));
    keep->setToolTip(QStringLiteral("Kept once it has worked, so it isn't asked for again."));
    keep->setChecked(s.keep && !s.once);
    keep->setVisible(!s.once);
    p.v->addSpacing(2);
    p.v->addWidget(keep);
    const auto check = [p, s] {
        p.ok->setEnabled(!p.field->text().isEmpty());
        p.ok->setToolTip(p.field->text().isEmpty() ? QStringLiteral("Type the %1 first.").arg(s.label.toLower()) : QString());
    };
    QObject::connect(p.field, &QLineEdit::textChanged, p.d, check);
    check();
    finish(p);
    std::optional<Typed> out;
    if (p.d->exec() == QDialog::Accepted) out = Typed{p.field->text(), keep->isChecked()};
    p.d->deleteLater();
    return out;
}

}  // namespace asks
