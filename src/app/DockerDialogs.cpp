#include "DockerDialogs.h"

#include "FileDialogs.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QVBoxLayout>

using namespace core::docker;

namespace {

void setTone(QLabel* l, const char* tone)
{
    l->setProperty("tone", QLatin1String(tone));
    l->style()->unpolish(l);
    l->style()->polish(l);
}

QLabel* muted(const QString& text = QString())
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}

QPlainTextEdit* textView()
{
    auto* t = new QPlainTextEdit;
    t->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    t->setLineWrapMode(QPlainTextEdit::NoWrap);
    return t;
}

// In a YAML file a tab is an error: the Tab key makes two spaces, and Enter keeps the line's indent.
class YamlKeys : public QObject {
public:
    explicit YamlKeys(QPlainTextEdit* e) : QObject(e), m_e(e) { e->installEventFilter(this); }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() != QEvent::KeyPress || m_e->isReadOnly()) return QObject::eventFilter(o, e);
        const auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Tab && k->modifiers() == Qt::NoModifier) {
            QTextCursor c = m_e->textCursor();
            c.insertText(QString(2 - c.positionInBlock() % 2, QLatin1Char(' ')));
            return true;
        }
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && k->modifiers() == Qt::NoModifier) {
            QTextCursor c = m_e->textCursor();
            const QString line = c.block().text().left(c.positionInBlock());
            qsizetype n = 0;
            while (n < line.size() && line.at(n) == QLatin1Char(' ')) ++n;
            c.insertText(QLatin1Char('\n') + QString(n + (line.trimmed().endsWith(QLatin1Char(':')) ? 2 : 0), QLatin1Char(' ')));
            m_e->ensureCursorVisible();
            return true;
        }
        return QObject::eventFilter(o, e);
    }

private:
    QPlainTextEdit* m_e;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The log

DockerLog::DockerLog(DockerHost& d, const QString& title, Command command, QWidget* parent) : QDialog(parent), m_d(d), m_command(std::move(command)), m_name(title)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("Log of %1").arg(title));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    m_lines = new QComboBox;
    for (const int n : {200, 1000, 5000, 20000}) m_lines->addItem(QStringLiteral("Last %1 Lines").arg(core::fmt::count(n)), n);
    m_only = new QLineEdit;
    m_only->setPlaceholderText(QStringLiteral("Only lines with"));
    m_only->setClearButtonEnabled(true);
    m_times = new QCheckBox(QStringLiteral("Times"));
    m_times->setToolTip(QStringLiteral("When each line was written."));
    m_follow = new QCheckBox(QStringLiteral("Follow"));
    m_follow->setToolTip(QStringLiteral("New lines appear by themselves."));
    m_follow->setChecked(true);
    top->addWidget(m_lines);
    top->addWidget(m_only, 1);
    top->addWidget(m_times);
    top->addWidget(m_follow);
    v->addLayout(top);
    m_view = textView();
    m_view->setReadOnly(true);
    v->addWidget(m_view, 1);
    auto* bottom = new QHBoxLayout;
    m_note = muted(QStringLiteral("Reading…"));
    auto* copy = new QPushButton(QStringLiteral("Copy All"));
    auto* save = new QPushButton(QStringLiteral("Save As…"));
    auto* close = new QPushButton(QStringLiteral("Close"));
    for (QPushButton* b : {copy, save, close}) b->setAutoDefault(false);
    bottom->addWidget(m_note, 1);
    bottom->addWidget(copy);
    bottom->addWidget(save);
    bottom->addWidget(close);
    v->addLayout(bottom);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(m_view->toPlainText()); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(save, &QPushButton::clicked, this, [this] {
        QString name = m_name;
        name.replace(QRegularExpression(QStringLiteral("[^\\w.-]+")), QStringLiteral("_"));
        const QString to = QFileDialog::getSaveFileName(this, QStringLiteral("Save the Log"), QDir::home().filePath(name + QStringLiteral(".log")),
                                                        QStringLiteral("Log Files (*.log *.txt);;All Files (*)"), nullptr, filedialogs::options());
        if (to.isEmpty()) return;
        QFile f(to);
        const bool ok = f.open(QIODevice::WriteOnly) && f.write(m_view->toPlainText().toUtf8()) >= 0;
        m_note->setText(ok ? QStringLiteral("Saved.") : QStringLiteral("Couldn't save it: %1").arg(f.errorString()));
    });
    connect(m_lines, &QComboBox::currentIndexChanged, this, &DockerLog::read);
    connect(m_times, &QCheckBox::toggled, this, &DockerLog::read);
    connect(m_only, &QLineEdit::textChanged, this, [this] { show(m_all.toUtf8()); });
    connect(m_follow, &QCheckBox::toggled, this, [this](bool on) {
        if (on) read();
    });
    m_again.setInterval(2000);
    connect(&m_again, &QTimer::timeout, this, [this] {
        if (m_follow->isChecked() && isVisible() && !isMinimized()) read();
    });
    m_again.start();
    resize(900, 560);
    read();
}

void DockerLog::read()
{
    if (m_reading) return;
    m_reading = true;
    QPointer<DockerLog> self(this);
    const int lines = m_lines->currentData().toInt();
    const bool times = m_times->isChecked();
    m_d.ask(m_command(lines, times), [self, lines, times](const DockerHost::Answer& a) {
        if (!self) return;
        self->m_reading = false;
        if (!a.ran) {
            self->m_note->setText(a.error.isEmpty() ? QStringLiteral("The server didn't answer.") : a.error);
            return;
        }
        if (lines != self->m_lines->currentData().toInt() || times != self->m_times->isChecked()) return self->read();   // chosen meanwhile
        if (a.code != 0) {
            self->m_note->setText(errorText(QString::fromUtf8(a.out + a.err), self->m_d.profile().user));
            return;
        }
        self->show(a.out);
    });
}

void DockerLog::show(const QByteArray& log)
{
    m_all = QString::fromUtf8(withoutColours(log));
    QString text = m_all;
    while (text.endsWith(QLatin1Char('\n'))) text.chop(1);
    const QString only = m_only->text();
    if (!only.isEmpty()) {
        QStringList keep;
        for (const QString& line : text.split(QLatin1Char('\n')))
            if (line.contains(only, Qt::CaseInsensitive)) keep << line;
        text = keep.join(QLatin1Char('\n'));
    }
    const qsizetype n = text.isEmpty() ? 0 : text.count(QLatin1Char('\n')) + 1;
    m_note->setText(n ? core::fmt::countOf(n, QStringLiteral("line"), QStringLiteral("lines"))
                      : only.isEmpty() ? QStringLiteral("It hasn't written anything.") : QStringLiteral("No line has that."));
    if (text == m_view->toPlainText()) return;
    // Someone reading further up, or marking text, stays where they are.
    QScrollBar *down = m_view->verticalScrollBar(), *side = m_view->horizontalScrollBar();
    const bool atEnd = m_first || down->value() >= down->maximum() - 1;
    if (!atEnd && m_view->textCursor().hasSelection()) return;
    const int y = down->value(), x = side->value();
    m_view->setPlainText(text);
    side->setValue(x);
    down->setValue(atEnd ? down->maximum() : y);
    m_first = false;
}

// ---------------------------------------------------------------------------------------------------------------
// A stack's file

ComposeEditor::ComposeEditor(DockerHost& d, SshConnection* c, const Stack& s, QWidget* parent) : QDialog(parent), m_d(d), m_conn(c), m_stack(s)
{
    build(QStringLiteral("File of %1").arg(s.name));
    m_where->setText(s.file());
    m_edit->setReadOnly(true);
    m_edit->setPlaceholderText(QStringLiteral("Reading…"));
    setBusy(true);
    if (!m_conn) return;
    struct Read {
        bool ok = false;
        core::config::OpenFile file;
        QString error;
    };
    QPointer<ComposeEditor> self(this);
    m_conn->run<Read>([path = s.file()](core::SshSession& ssh) {
        Read r;
        r.ok = core::config::open(ssh, path, &r.file, &r.error);
        return r;
    }, [self](const Read& r) {
        if (!self) return;
        self->m_edit->setPlaceholderText(QString());
        self->setBusy(false);
        if (!r.ok) return self->tell(r.error, "err");
        self->m_file = r.file;
        self->m_read = true;
        self->m_edit->setPlainText(r.file.text);
        self->m_edit->setReadOnly(!r.file.writable);
        self->tell(r.file.writable ? QStringLiteral("The version before each save is kept beside it, as %1.").arg(core::config::olderVersionOf(r.file.path).section(QLatin1Char('/'), -1))
                                   : QStringLiteral("This user may only read the file."), r.file.writable ? "" : "warn");
        self->showButtons();
    });
}

ComposeEditor::ComposeEditor(DockerHost& d, const QString& home, QWidget* parent) : QDialog(parent), m_d(d), m_home(home), m_new(true), m_read(true)
{
    build(QStringLiteral("New Stack"));
    m_edit->setPlainText(QString::fromUtf8(newStackText()));
    m_file.text = m_edit->toPlainText();
    tell(QStringLiteral("Most programs' own pages have a compose file to paste here. A stack keeps its file, so it can be updated and made again."), "");
    showButtons();
}

void ComposeEditor::build(const QString& title)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);
    m_where = muted();
    m_where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (m_new) {
        auto* f = new QFormLayout;
        m_name = new QLineEdit;
        m_name->setPlaceholderText(QStringLiteral("jellyfin"));
        f->addRow(QStringLiteral("Name"), m_name);
        f->addRow(QStringLiteral("Folder"), m_where);
        v->addLayout(f);
        connect(m_name, &QLineEdit::textChanged, this, &ComposeEditor::showButtons);
    } else {
        v->addWidget(m_where);
    }
    m_edit = textView();
    new YamlKeys(m_edit);
    v->addWidget(m_edit, 1);
    m_note = new QLabel;
    m_note->setTextFormat(Qt::PlainText);
    m_note->setWordWrap(true);
    m_note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_note);
    auto* row = new QHBoxLayout;
    m_check = new QPushButton(QStringLiteral("Check"));
    m_check->setToolTip(QStringLiteral("Asks Docker whether it understands the file. Nothing is saved or started."));
    m_save = new QPushButton;
    m_start = new QPushButton;
    m_start->setObjectName(QStringLiteral("primary"));
    m_start->setToolTip(QStringLiteral("Containers whose part of the file changed are made again; the others go on."));
    auto* close = new QPushButton(QStringLiteral("Close"));
    for (QPushButton* b : {m_check, m_save, m_start, close}) b->setAutoDefault(false);
    row->addWidget(m_check);
    row->addStretch(1);
    row->addWidget(close);
    row->addWidget(m_save);
    row->addWidget(m_start);
    v->addLayout(row);
    connect(m_check, &QPushButton::clicked, this, &ComposeEditor::check);
    connect(m_save, &QPushButton::clicked, this, [this] { save(false); });
    connect(m_start, &QPushButton::clicked, this, [this] { save(true); });
    connect(close, &QPushButton::clicked, this, &ComposeEditor::reject);
    connect(m_edit, &QPlainTextEdit::textChanged, this, &ComposeEditor::showButtons);
    resize(820, 620);
}

QString ComposeEditor::folder() const
{
    if (!m_new) return m_stack.folder.isEmpty() ? core::parentRemote(m_stack.file()) : m_stack.folder;
    return m_home + QStringLiteral("/docker/") + m_name->text().trimmed();
}

bool ComposeEditor::changed() const { return m_read && !m_edit->isReadOnly() && m_edit->toPlainText() != m_file.text; }

void ComposeEditor::tell(const QString& text, const char* tone)
{
    m_note->setText(text);
    m_note->setObjectName(*tone ? QString() : QStringLiteral("muted"));
    setTone(m_note, tone);
}

void ComposeEditor::setBusy(bool on)
{
    m_busy = on;
    showButtons();
}

void ComposeEditor::showButtons()
{
    const bool anyway = m_force || (!m_badText.isEmpty() && m_badText == m_edit->toPlainText());
    m_save->setText(m_new ? QStringLiteral("Create") : anyway ? QStringLiteral("Save Anyway") : QStringLiteral("Save"));
    m_start->setText(m_new ? QStringLiteral("Create and Start") : anyway ? QStringLiteral("Save Anyway and Start") : QStringLiteral("Save and Start"));
    QString why = m_busy ? QStringLiteral("One moment…") : !m_read ? QStringLiteral("The file couldn't be read.") : m_edit->isReadOnly() ? QStringLiteral("This user may only read the file.") : QString();
    if (m_new) {
        const QString name = m_name->text().trimmed();
        // Compose's own rule for a stack's name.
        static const QRegularExpression ok(QStringLiteral("^[a-z0-9][a-z0-9_-]*$"));
        m_where->setText(name.isEmpty() ? QStringLiteral("In %1/docker").arg(m_home) : folder());
        if (why.isEmpty() && !ok.match(name).hasMatch()) why = name.isEmpty() ? QStringLiteral("Type a name first.") : QStringLiteral("Small letters, digits, dashes and underscores; the first one a letter or a digit.");
        else if (why.isEmpty() && m_d.host().stack(name)) why = QStringLiteral("There's a stack with that name already.");
    }
    m_save->setEnabled(why.isEmpty() && (m_new || changed()));
    m_save->setToolTip(!why.isEmpty() ? why : m_new || changed() ? QString() : QStringLiteral("Nothing was changed."));
    m_start->setEnabled(why.isEmpty());
    m_start->setToolTip(why.isEmpty() ? QStringLiteral("Containers whose part of the file changed are made again; the others go on.") : why);
    m_check->setEnabled(!m_busy && m_read);
}

void ComposeEditor::checkThen(std::function<void()> good)
{
    const QString text = m_edit->toPlainText();
    setBusy(true);
    tell(QStringLiteral("Asking Docker…"), "");
    QPointer<ComposeEditor> self(this);
    m_d.ask(checkCommand(m_d.host().cli, folder(), m_new ? m_name->text().trimmed().toLower() : m_stack.nameKnown ? m_stack.name : QString(), text.toUtf8()),
            [self, text, good](const DockerHost::Answer& a) {
                if (!self) return;
                self->setBusy(false);
                if (!a.ran) return self->tell(a.error.isEmpty() ? QStringLiteral("The server didn't answer.") : a.error, "err");
                if (a.code == 0) {
                    self->m_badText.clear();
                    self->showButtons();
                    return good();
                }
                const QString error = errorText(QString::fromUtf8(a.out + a.err), self->m_d.profile().user);
                self->m_badText = text;
                self->showButtons();
                self->tell(error, "err");
                static const QRegularExpression at(QStringLiteral("\\b[Ll]ine (\\d+)"));      // "Line 5: did not find expected key"
                if (const auto m = at.match(error); m.hasMatch()) {
                    const QTextBlock b = self->m_edit->document()->findBlockByNumber(m.captured(1).toInt() - 1);
                    if (b.isValid()) {
                        QTextCursor c(b);
                        c.select(QTextCursor::LineUnderCursor);
                        self->m_edit->setTextCursor(c);
                        self->m_edit->centerCursor();
                    }
                }
            });
}

void ComposeEditor::check()
{
    checkThen([this] { tell(QStringLiteral("Docker understands it."), "ok"); });
}

void ComposeEditor::save(bool start)
{
    if (m_busy || !m_read) return;
    if (!m_new && (m_force || (!m_badText.isEmpty() && m_badText == m_edit->toPlainText()))) return write(start);
    checkThen([this, start] { write(start); });
}

void ComposeEditor::write(bool start)
{
    const QString text = m_edit->toPlainText();
    QPointer<ComposeEditor> self(this);
    if (m_new) {
        Stack s;
        s.name = m_name->text().trimmed();
        s.folder = folder();
        s.files = QStringList{s.folder + QStringLiteral("/compose.yml")};
        setBusy(true);
        m_d.change(QStringLiteral("stack:") + s.name, QStringLiteral("Making %1").arg(s.name), newStackCommand(s.folder, text.toUtf8()), [self, s, text, start](bool ok, const QString& t) {
            if (!self) return;
            self->setBusy(false);
            if (!ok) return self->tell(t, "err");
            self->m_file.text = text;
            if (start) emit self->startWanted(s);
            else emit self->said(QStringLiteral("%1 is made. Start runs it.").arg(s.name), false);
            self->accept();
        });
        return;
    }
    if (!changed()) {
        if (!start) return tell(QStringLiteral("Nothing was changed."), "");
        emit startWanted(m_stack);
        return accept();
    }
    if (!m_conn) return;
    struct Wrote {
        core::config::Saved how = core::config::Saved::Failed;
        core::config::OpenFile file;
        QString error;
    };
    setBusy(true);
    tell(QStringLiteral("Saving…"), "");
    m_conn->run<Wrote>([file = m_file, text, force = m_force](core::SshSession& ssh) {
        Wrote w;
        w.file = file;
        w.how = core::config::save(ssh, &w.file, text, force, &w.error);
        return w;
    }, [self, text, start](const Wrote& w) {
        if (!self) return;
        self->setBusy(false);
        if (w.how == core::config::Saved::ChangedMeanwhile) {
            self->m_force = true;
            self->showButtons();
            return self->tell(QStringLiteral("Someone else changed the file on the server since it was opened. Save Anyway replaces that version (it's kept as .before-save)."), "warn");
        }
        if (w.how == core::config::Saved::Failed) return self->tell(w.error, "err");
        self->m_force = false;
        self->m_file = w.file;
        self->m_file.text = text;
        self->showButtons();
        self->tell(QStringLiteral("Saved. The stack takes it up when it's started again: Save and Start does that."), "ok");
        if (!start) return;
        emit self->startWanted(self->m_stack);
        self->accept();
    });
}

void ComposeEditor::reject()
{
    if (!isVisible()) return QDialog::reject();
    if (changed() && QMessageBox::question(this, windowTitle(), QStringLiteral("Close without saving your changes?"), QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard) return;
    QDialog::reject();
}

// ---------------------------------------------------------------------------------------------------------------
// Clean Up

CleanDialog::CleanDialog(DockerHost& d, QWidget* parent) : AskDialog(QStringLiteral("Clean Up"), QStringLiteral("Clean Up"), parent, true), m_d(d)
{
    say(QStringLiteral("Only what's ticked goes. Volumes, which hold your programs' data, are never in this list: they're removed one by one under Volumes."));
    m_list = new QTableWidget(0, 4);
    m_list->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("What It Is"), QStringLiteral("Size"), QStringLiteral("Good to Know")});
    for (int c = 0; c < 4; ++c) m_list->horizontalHeaderItem(c)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_list->verticalHeader()->hide();
    m_list->setShowGrid(false);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setWordWrap(false);
    m_list->horizontalHeader()->setStretchLastSection(true);
    m_list->horizontalHeader()->setHighlightSections(false);
    m_list->setMinimumHeight(260);
    body()->addWidget(m_list, 1);
    auto* row = new QHBoxLayout;
    auto* all = new QPushButton(QStringLiteral("Tick All"));
    auto* none = new QPushButton(QStringLiteral("Tick None"));
    for (QPushButton* b : {all, none}) b->setAutoDefault(false);
    m_sum = new QLabel;
    row->addWidget(m_sum, 1);
    row->addWidget(all);
    row->addWidget(none);
    body()->addLayout(row);
    m_measuring = say(QString(), true);
    auto tick = [this](bool on) {
        for (int r = 0; r < m_list->rowCount(); ++r) m_list->item(r, 0)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    };
    connect(all, &QPushButton::clicked, this, [tick] { tick(true); });
    connect(none, &QPushButton::clicked, this, [tick] { tick(false); });
    connect(m_list, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (m_filling || it->column() != 0) return;
        m_ticks.insert(it->data(Qt::UserRole).toString(), it->checkState() == Qt::Checked);
        count();
    });
    connect(&d, &DockerHost::sizesChanged, this, &CleanDialog::fill);
    connect(&d, &DockerHost::changed, this, &CleanDialog::fill);
    resize(840, 520);
    fill();
    if (!d.sizes().ok) d.measure();
}

void CleanDialog::fill()
{
    m_filling = true;
    const QList<Leftover> all = leftovers(m_d.host(), m_d.sizes());
    m_list->setRowCount(int(all.size()));
    for (int r = 0; r < all.size(); ++r) {
        const Leftover& one = all.at(r);
        const QString key = QStringLiteral("%1:%2").arg(int(one.kind)).arg(one.id);
        auto* name = new QTableWidgetItem(one.text);
        name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        name->setData(Qt::UserRole, key);
        name->setData(Qt::UserRole + 1, int(one.kind));
        name->setData(Qt::UserRole + 2, one.id);
        name->setData(Qt::UserRole + 3, one.size);
        name->setCheckState(m_ticks.value(key, one.usual) ? Qt::Checked : Qt::Unchecked);
        name->setToolTip(one.text);
        m_list->setItem(r, 0, name);
        m_list->setItem(r, 1, new QTableWidgetItem(leftoverText(one.kind)));
        m_list->setItem(r, 2, new QTableWidgetItem(one.size >= 0 ? core::fmt::size(one.size) : QString()));
        auto* note = new QTableWidgetItem(one.note);
        note->setToolTip(one.note);
        m_list->setItem(r, 3, note);
    }
    m_list->resizeColumnsToContents();
    m_list->setColumnWidth(0, qBound(200, m_list->columnWidth(0) + 12, 340));
    m_measuring->setText(m_d.measuring() ? QStringLiteral("Looking for what's left over from building images…") : all.isEmpty() ? QStringLiteral("There's nothing to clean up.") : QString());
    m_measuring->setVisible(!m_measuring->text().isEmpty());
    m_filling = false;
    count();
}

void CleanDialog::count()
{
    qint64 bytes = 0;
    int n = 0;
    for (int r = 0; r < m_list->rowCount(); ++r) {
        const QTableWidgetItem* it = m_list->item(r, 0);
        if (it->checkState() != Qt::Checked) continue;
        ++n;
        bytes += qMax<qint64>(0, it->data(Qt::UserRole + 3).toLongLong());
    }
    // (images share parts, so what's gained can be less than their sizes together)
    m_sum->setText(!n ? QStringLiteral("Nothing is ticked.")
                      : bytes ? QStringLiteral("%1, up to %2").arg(core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")), core::fmt::size(bytes))
                              : core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")));
    setReady(n > 0, QStringLiteral("Nothing is ticked."));
}

DockerHost::Clean CleanDialog::chosen() const
{
    DockerHost::Clean c;
    for (int r = 0; r < m_list->rowCount(); ++r) {
        const QTableWidgetItem* it = m_list->item(r, 0);
        if (it->checkState() != Qt::Checked) continue;
        const QString id = it->data(Qt::UserRole + 2).toString();
        switch (Leftover::Kind(it->data(Qt::UserRole + 1).toInt())) {
        case Leftover::StoppedContainer: c.containers << id; break;
        case Leftover::UnusedImage: c.images << id; break;
        case Leftover::UnusedNetwork: c.networks << id; break;
        case Leftover::BuildCache: c.cache = true; break;
        }
    }
    return c;
}

// ---------------------------------------------------------------------------------------------------------------

namespace dockerdialogs {

namespace {
QScrollArea* scrolled(QWidget* inner)
{
    auto* s = new QScrollArea;
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setWidget(inner);
    s->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    return s;
}
QLabel* value(const QString& text)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
}  // namespace

QDialog* details(DockerHost& d, const Container& c, QWidget* parent)
{
    auto* w = new QDialog(parent);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setWindowTitle(c.name);
    auto* v = new QVBoxLayout(w);
    auto* tabs = new QTabWidget;
    v->addWidget(tabs, 1);

    auto* about = new QWidget;
    auto* f = new QFormLayout(about);
    f->setHorizontalSpacing(18);
    f->setVerticalSpacing(7);
    QStringList text;
    for (const auto& one : facts(c, d.host())) {
        auto* k = new QLabel(one.first);
        k->setObjectName(QStringLiteral("muted"));
        f->addRow(k, value(one.second));
        text << one.first + QStringLiteral(": ") + one.second;
    }
    tabs->addTab(scrolled(about), QStringLiteral("About"));

    auto* variables = new QWidget;
    auto* vv = new QVBoxLayout(variables);
    auto* note = muted(QStringLiteral("Reading…"));
    vv->addWidget(note);
    auto* showAll = new QCheckBox(QStringLiteral("Show Passwords and Keys"));
    showAll->hide();
    vv->addWidget(showAll);
    auto* list = new QFormLayout;
    list->setHorizontalSpacing(18);
    list->setVerticalSpacing(7);
    vv->addLayout(list);
    vv->addStretch(1);
    tabs->addTab(scrolled(variables), QStringLiteral("Variables"));
    QPointer<QDialog> self(w);
    d.ask(variablesCommand(d.host().cli, c.id), [self, note, list, showAll](const DockerHost::Answer& a) {
        if (!self) return;
        const QList<Variable> all = parseVariables(a.out);
        note->setText(!a.good() ? errorText(QString::fromUtf8(a.out + a.err)) : all.isEmpty() ? QStringLiteral("It has none.")
                                : QStringLiteral("What the container was told when it was made. They're changed in the stack's file."));
        bool secrets = false;
        for (const Variable& one : all) {
            secrets = secrets || one.secret;
            auto* k = value(one.name);
            k->setObjectName(QStringLiteral("muted"));
            k->setWordWrap(false);
            auto* l = value(one.secret ? QStringLiteral("••••••••") : one.value);
            if (one.secret) QObject::connect(showAll, &QCheckBox::toggled, l, [l, one](bool on) { l->setText(on ? one.value : QStringLiteral("••••••••")); });
            list->addRow(k, l);
        }
        showAll->setVisible(secrets);
    });

    auto* raw = textView();
    raw->setReadOnly(true);
    raw->setPlaceholderText(QStringLiteral("Reading…"));
    auto* rawPage = new QWidget;
    auto* rv = new QVBoxLayout(rawPage);
    rv->addWidget(muted(QStringLiteral("Everything Docker knows about it, passwords included.")));
    rv->addWidget(raw, 1);
    tabs->addTab(rawPage, QStringLiteral("All of It"));
    QObject::connect(tabs, &QTabWidget::currentChanged, w, [&d, id = c.id, self, raw](int i) {
        if (i != 2 || !raw->toPlainText().isEmpty()) return;
        d.ask(detailsCommand(d.host().cli, id), [self, raw](const DockerHost::Answer& a) {
            if (self) raw->setPlainText(QString::fromUtf8(a.good() ? a.out : a.out + a.err));
        });
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* copy = buttons->addButton(QStringLiteral("Copy"), QDialogButtonBox::ActionRole);
    copy->setToolTip(QStringLiteral("What's under About, as text."));
    QObject::connect(copy, &QPushButton::clicked, w, [text] { QApplication::clipboard()->setText(text.join(QLatin1Char('\n'))); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, w, &QDialog::reject);
    v->addWidget(buttons);
    w->resize(620, 560);
    return w;
}

AskDialog* removeVolume(const Volume& volume, std::function<void()> work, QWidget* parent)
{
    const core::ts::Ask ask = askRemove(volume);
    auto* d = new AskDialog(ask.title, ask.yes, parent, true);
    d->say(ask.text);
    const QString name = volume.nameless() ? volume.name.left(12) : volume.name;
    auto* f = new QFormLayout;
    auto* e = new QLineEdit;
    e->setPlaceholderText(name);
    f->addRow(QStringLiteral("Type Its Name"), e);
    d->body()->addLayout(f);
    auto check = [d, e, name] { d->setReady(e->text().trimmed() == name, QStringLiteral("Type %1 to be sure it's the right one.").arg(name)); };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    d->setWork([work](Tailnet::Done done) {
        done(true, QString());
        work();
    });
    e->setFocus();
    return d;
}

}  // namespace dockerdialogs
