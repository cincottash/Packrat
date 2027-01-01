#include "DockerDialogs.h"

#include "DockerTabs.h"         // FactGrid
#include "FileDialogs.h"
#include "ReadOnly.h"
#include "ScrollArea.h"
#include "Themes.h"
#include "core/Format.h"

#include <QDialogButtonBox>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QVBoxLayout>

using namespace core::docker;

namespace {

QColor color(const char* key)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QLatin1String(key))) : QApplication::palette().color(QPalette::Text);
}

// "", "ok", "warn", "err": a line of its own color; without one it's muted. (The style sheet's rule for a name wins over the
// one for a tone, so a line has either.)
void say(QLabel* l, const QString& text, const char* tone = "")
{
    l->setText(text);
    const QString name = *tone ? QString() : QStringLiteral("muted");
    if (l->objectName() == name && l->property("tone").toString() == QLatin1String(tone)) return;
    l->setObjectName(name);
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

void readable(QPlainTextEdit* t)
{
    t->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    t->setLineWrapMode(QPlainTextEdit::NoWrap);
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

// The names before the colons and the remarks in colors of their own.
class YamlColors : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString& text) override
    {
        static const QRegularExpression key(QStringLiteral("^\\s*(?:-\\s+)*([^\\s#:'\"-][^:#]*?)\\s*:(?=\\s|$)")), remark(QStringLiteral("(?:^|\\s)(#.*)$"));
        if (const auto m = key.match(text); m.hasMatch()) setFormat(int(m.capturedStart(1)), int(m.capturedLength(1)), color("accent"));
        if (const auto m = remark.match(text); m.hasMatch() && text.left(m.capturedStart(1)).count(QLatin1Char('"')) % 2 == 0 && text.left(m.capturedStart(1)).count(QLatin1Char('\'')) % 2 == 0)
            setFormat(int(m.capturedStart(1)), int(m.capturedLength(1)), color("muted"));
    }
};

}  // namespace

// A text with its lines numbered; the one with a mistake has a red ground.
class CodeEdit : public QPlainTextEdit {
public:
    CodeEdit()
    {
        readable(this);
        m_side = new Side(this);
        new YamlKeys(this);
        m_colors = new YamlColors(document());
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { fit(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& r, int dy) {
            if (dy) m_side->scroll(0, dy);
            else m_side->update(0, r.y(), m_side->width(), r.height());
        });
        connect(this, &QPlainTextEdit::textChanged, this, [this] { mark(-1); });
        fit();
    }
    void mark(int line)                    // from 1; -1: none
    {
        if (line < 0 && extraSelections().isEmpty()) return;
        const QTextBlock b = document()->findBlockByNumber(line - 1);
        if (line < 0 || !b.isValid()) return setExtraSelections({});
        QTextEdit::ExtraSelection one;
        one.format.setBackground(color("err_bg"));
        one.format.setProperty(QTextFormat::FullWidthSelection, true);
        one.cursor = QTextCursor(b);
        setExtraSelections({one});
        QTextCursor c(b);
        c.movePosition(QTextCursor::EndOfBlock);
        setTextCursor(c);
        centerCursor();
        setFocus();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QPlainTextEdit::resizeEvent(e);
        fit();
    }
    void changeEvent(QEvent* e) override
    {
        QPlainTextEdit::changeEvent(e);
        if (e->type() == QEvent::PaletteChange && m_colors) m_colors->rehighlight();
        if (e->type() == QEvent::FontChange && m_side) fit();
    }

private:
    class Side : public QWidget {
    public:
        explicit Side(CodeEdit* e) : QWidget(e), m_e(e) {}

    protected:
        void paintEvent(QPaintEvent* e) override { m_e->paintSide(e->rect()); }

    private:
        CodeEdit* m_e;
    };
    void fit()
    {
        const int w = fontMetrics().horizontalAdvance(QLatin1Char('9')) * qMax(2, int(QString::number(blockCount()).size())) + 22;
        setViewportMargins(w, 0, 0, 0);
        const QRect r = contentsRect();
        m_side->setGeometry(r.left(), r.top(), w, r.height());
    }
    void paintSide(const QRect& r)
    {
        QPainter p(m_side);
        p.setFont(font());
        const int marked = extraSelections().isEmpty() ? -1 : extraSelections().first().cursor.blockNumber();
        QTextBlock b = firstVisibleBlock();
        qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
        for (; b.isValid() && top <= r.bottom(); b = b.next()) {
            const qreal h = blockBoundingRect(b).height();
            if (b.isVisible() && top + h >= r.top()) {
                p.setPen(b.blockNumber() == marked ? color("err") : color("muted"));
                p.drawText(QRectF(0, top, m_side->width() - 12, h), Qt::AlignRight | Qt::AlignVCenter, QString::number(b.blockNumber() + 1));
            }
            top += h;
        }
    }
    Side* m_side = nullptr;
    YamlColors* m_colors = nullptr;
};

// ---------------------------------------------------------------------------------------------------------------
// The log

// Errors red, warnings yellow, the time before a line quiet: by the words programs mark their lines with.
class LogColors : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    bool times = false;

protected:
    void highlightBlock(const QString& text) override
    {
        static const QRegularExpression time(QStringLiteral("^(?:\\S+\\s+\\| )?\\s*(?:\\d+/\\d+\\s+)?\\d+:\\d\\d:\\d\\d [AP]M "));
        const char* tone = toneOf(text);
        int from = 0;
        if (times)
            if (const auto m = time.match(text); m.hasMatch()) {
                from = int(m.capturedLength());
                setFormat(0, from, color("muted"));
            }
        if (tone) setFormat(from, int(text.size()) - from, color(tone));
    }

private:
    static const char* toneOf(const QString& text)
    {
        // "[ERR]", "ERROR:", "level=error", "\"level\":\"error\"", "[error]", "Error: ..."; not "0 errors" or "/error.html".
        static const QRegularExpression bad(QStringLiteral("(?:^|[\\s\\[(<\"'|=:])(?:ERROR|ERR|FTL|FATAL|CRITICAL|CRIT|PANIC|EMERG|ALERT|SEVERE)(?:$|[\\s\\])>\"'|:])"
                                                           "|[\\[(<\"=](?:[Ee]rror|[Ee]rr|[Ff]atal|[Cc]ritical|[Cc]rit|[Pp]anic|[Ee]merg|[Aa]lert)[\\])>\"]|\\blevel=\"?(?:error|fatal|panic|critical)\\b"
                                                           "|(?:^|\\| |\\] |M )(?:[Ee]rror|[Ff]atal|[Pp]anic|[A-Z]\\w*(?:Error|Exception))\\s*:"));
        static const QRegularExpression odd(QStringLiteral("(?:^|[\\s\\[(<\"'|=:])(?:WARNING|WARN|WRN)(?:$|[\\s\\])>\"'|:])|[\\[(<\"=](?:[Ww]arning|[Ww]arn|[Ww]rn)[\\])>\"]|\\blevel=\"?warn|(?:^|\\| |\\] |M )[Ww]arning\\s*:"));
        auto has = [&text](const char* s) { return text.contains(QLatin1String(s), Qt::CaseInsensitive); };
        if ((has("err") || has("fatal") || has("crit") || has("panic") || has("alert") || has("emerg") || has("severe") || has("ftl") || has("exception")) && bad.match(text).hasMatch()) return "err";
        return (has("warn") || has("wrn")) && odd.match(text).hasMatch() ? "warn" : nullptr;
    }
};

DockerLog::DockerLog(DockerHost& d, const QString& title, Command command, QWidget* parent, bool times) : QDialog(parent), m_d(d), m_command(std::move(command)), m_name(title)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("Log of %1").arg(title));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(12);
    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    m_lines = new QComboBox;
    for (const int n : {200, 1000, 5000, 20000}) m_lines->addItem(QStringLiteral("Last %1 Lines").arg(core::fmt::count(n)), n);
    m_only = new QLineEdit;
    m_only->setPlaceholderText(QStringLiteral("Only Lines With"));
    m_only->setClearButtonEnabled(true);
    m_times = new QCheckBox(QStringLiteral("Times"));
    m_times->setToolTip(QStringLiteral("When each line was written."));
    m_times->setVisible(times);
    m_follow = new QCheckBox(QStringLiteral("Follow"));
    m_follow->setToolTip(QStringLiteral("New lines appear by themselves."));
    m_follow->setChecked(true);
    top->addWidget(m_lines);
    top->addWidget(m_only, 1);
    top->addWidget(m_times);
    top->addWidget(m_follow);
    v->addLayout(top);
    m_view = new QPlainTextEdit;
    readable(m_view);
    m_view->setReadOnly(true);
    m_colors = new LogColors(m_view->document());
    v->addWidget(m_view, 1);
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    m_note = muted(QStringLiteral("Reading…"));
    auto* copy = new QPushButton(QStringLiteral("Copy All"));
    copy->setToolTip(QStringLiteral("The lines shown."));
    auto* save = new QPushButton(QStringLiteral("Save As…"));
    auto* close = new QPushButton(QStringLiteral("Close"));
    for (QPushButton* b : {copy, save, close}) b->setAutoDefault(false);
    bottom->addWidget(m_note, 1);
    bottom->addWidget(copy);
    bottom->addWidget(save);
    bottom->addWidget(close);
    v->addLayout(bottom);
    m_said.setSingleShot(true);
    m_said.setInterval(2500);
    connect(&m_said, &QTimer::timeout, this, &DockerLog::showNote);
    connect(copy, &QPushButton::clicked, this, [this] {
        const QString all = m_view->toPlainText();
        if (all.isEmpty()) return sayFor(QStringLiteral("There's nothing to copy."), "warn");
        QApplication::clipboard()->setText(all);
        sayFor(QStringLiteral("Copied %1.").arg(core::fmt::countOf(m_view->document()->blockCount(), QStringLiteral("line"), QStringLiteral("lines"))), "ok");
    });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(save, &QPushButton::clicked, this, [this] {
        QString name = m_name;
        name.replace(QRegularExpression(QStringLiteral("[^\\w.-]+")), QStringLiteral("_"));
        const QString to = QFileDialog::getSaveFileName(this, QStringLiteral("Save the Log"), QDir::home().filePath(name + QStringLiteral(".log")),
                                                        QStringLiteral("Log Files (*.log *.txt);;All Files (*)"), nullptr, filedialogs::options());
        if (to.isEmpty()) return;
        QFile f(to);
        const bool ok = f.open(QIODevice::WriteOnly) && f.write(m_view->toPlainText().toUtf8()) >= 0;
        sayFor(ok ? QStringLiteral("Saved.") : QStringLiteral("It couldn't be saved: %1").arg(f.errorString()), ok ? "ok" : "err");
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
    m_view->setFocus();
    read();
}

void DockerLog::changeEvent(QEvent* e)
{
    QDialog::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && m_colors) m_colors->rehighlight();
}

void DockerLog::sayFor(const QString& text, const char* tone)
{
    say(m_note, text, tone);
    m_said.start();
}

void DockerLog::showNote()
{
    if (!m_said.isActive()) say(m_note, m_count, m_bad ? "err" : "");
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
        self->m_bad = !a.good();
        if (!a.ran) {
            self->m_count = a.error.isEmpty() ? QStringLiteral("The server didn't answer.") : a.error;
            return self->showNote();
        }
        if (lines != self->m_lines->currentData().toInt() || times != self->m_times->isChecked()) return self->read();   // chosen meanwhile
        if (a.code != 0) {
            self->m_count = errorText(QString::fromUtf8(a.out + a.err), self->m_d.profile().user);
            return self->showNote();
        }
        self->m_withTimes = times;
        self->show(a.out);
    });
}

void DockerLog::show(const QByteArray& log)
{
    m_all = QString::fromUtf8(withoutColours(log));
    QString text = m_withTimes ? localTimes(m_all) : m_all;
    while (text.endsWith(QLatin1Char('\n'))) text.chop(1);
    const qsizetype whole = text.isEmpty() ? 0 : text.count(QLatin1Char('\n')) + 1;
    const QString only = m_only->text();
    if (!only.isEmpty()) {
        QStringList keep;
        for (const QString& line : text.split(QLatin1Char('\n')))
            if (line.contains(only, Qt::CaseInsensitive)) keep << line;
        text = keep.join(QLatin1Char('\n'));
    }
    const qsizetype n = text.isEmpty() ? 0 : text.count(QLatin1Char('\n')) + 1;
    m_count = !whole ? QStringLiteral("It hasn't written anything.") : only.isEmpty() ? core::fmt::countOf(n, QStringLiteral("line"), QStringLiteral("lines"))
              : n ? QStringLiteral("%1 of %2").arg(core::fmt::count(n), core::fmt::countOf(whole, QStringLiteral("line"), QStringLiteral("lines"))) : QStringLiteral("No line has that.");
    showNote();
    m_colors->times = m_withTimes;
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
    m_edit->setReadOnly(true);
    m_edit->setPlaceholderText(QStringLiteral("Reading…"));
    openFile();
}

ComposeEditor::ComposeEditor(DockerHost& d, SshConnection* c, const QString& home, QWidget* parent) : QDialog(parent), m_d(d), m_conn(c), m_home(home), m_new(true), m_read(true)
{
    build(QStringLiteral("New Stack"));
    fitText();
    tell(QStringLiteral("Most programs' own pages have a compose file to paste here. A stack keeps its file, so it can be updated and made again."), "");
    showButtons();
    m_name->setFocus();
}

QPlainTextEdit* ComposeEditor::editor() const { return m_edit; }

void ComposeEditor::openFile()
{
    setBusy(QStringLiteral("The file is being read."));
    if (!m_conn) return;
    struct Read {
        bool ok = false;
        core::config::OpenFile file;
        QString error;
    };
    QPointer<ComposeEditor> self(this);
    m_conn->run<Read>([path = m_stack.file()](core::SshSession& ssh) {
        Read r;
        r.ok = core::config::open(ssh, path, &r.file, &r.error);
        return r;
    }, [self](const Read& r) {
        if (!self) return;
        self->m_edit->setPlaceholderText(QString());
        self->setBusy(QString());
        if (!r.ok) return self->tell(QStringLiteral("The file couldn't be read. %1").arg(r.error), "err");
        self->m_file = r.file;
        self->m_read = true;
        self->m_edit->setPlainText(r.file.text);
        const QString locked = self->m_d.locked();
        self->m_edit->setReadOnly(!r.file.writable || !locked.isEmpty());
        self->tell(!locked.isEmpty() ? locked : r.file.writable ? QStringLiteral("The version before each save is kept beside it, as %1.").arg(core::config::olderVersionOf(r.file.path).section(QLatin1Char('/'), -1))
                                   : QStringLiteral("Your user name on the server may read this file, but not change it."), r.file.writable && locked.isEmpty() ? "" : "warn");
        self->showButtons();
        self->m_edit->setFocus();
    });
}

void ComposeEditor::build(const QString& title)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(12);
    m_where = muted();
    m_where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (m_new) {
        auto* g = new QGridLayout;                     // the name; under it where the stack will be, or what's wrong with the name
        g->setHorizontalSpacing(12);
        g->setVerticalSpacing(6);
        auto* label = new QLabel(QStringLiteral("Name"));
        m_name = new QLineEdit;
        m_name->setPlaceholderText(QStringLiteral("my-stack"));
        label->setBuddy(m_name);
        g->addWidget(label, 0, 0);
        g->addWidget(m_name, 0, 1);
        g->addWidget(m_where, 1, 1);
        g->setColumnStretch(1, 1);
        v->addLayout(g);
        connect(m_name, &QLineEdit::textChanged, this, [this] {
            fitText();
            showButtons();
        });
    } else {
        m_where->setText(m_stack.file());
        v->addWidget(m_where);
    }
    m_edit = new CodeEdit;
    v->addWidget(m_edit, 1);
    m_note = new QLabel;
    m_note->setTextFormat(Qt::PlainText);
    m_note->setWordWrap(true);
    m_note->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_note->setMinimumHeight(2 * m_note->fontMetrics().lineSpacing());       // (what is said there doesn't move the text)
    v->addWidget(m_note);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_check = new QPushButton(QStringLiteral("Check"));
    m_save = new QPushButton(m_new ? QStringLiteral("Create") : QStringLiteral("Save"));
    m_start = new QPushButton(m_new ? QStringLiteral("Create and Start") : QStringLiteral("Save and Start"));
    m_start->setObjectName(QStringLiteral("primary"));
    auto* close = new QPushButton(m_new ? QStringLiteral("Cancel") : QStringLiteral("Close"));
    for (QPushButton* b : {m_check, m_save, m_start, close}) b->setAutoDefault(false);
    row->addWidget(m_check);
    row->addStretch(1);
    row->addWidget(m_start);
    row->addWidget(m_save);
    row->addWidget(close);
    v->addLayout(row);
    connect(m_check, &QPushButton::clicked, this, &ComposeEditor::check);
    connect(m_save, &QPushButton::clicked, this, [this] { save(false); });
    connect(m_start, &QPushButton::clicked, this, [this] { save(true); });
    connect(close, &QPushButton::clicked, this, &ComposeEditor::reject);
    connect(m_edit, &QPlainTextEdit::textChanged, this, &ComposeEditor::showButtons);
    connect(&m_d, &DockerHost::working, this, [this] {
        if (const QString now = m_d.doing(key()); m_starting && !now.isEmpty()) tell(now + QStringLiteral("…"), "accent");
    });
    // Locked while it is open: what was typed stays, and can be saved once the lock is off.
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] {
        if (m_read && !m_new && m_d.locked().isEmpty()) m_edit->setReadOnly(!m_file.writable);
        if (m_read && m_busy.isEmpty()) tell(m_d.locked(), "warn");
        showButtons();
    });
    resize(820, 640);
}

QString ComposeEditor::folder() const
{
    if (!m_new) return m_stack.folder.isEmpty() ? core::parentRemote(m_stack.file()) : m_stack.folder;
    return m_home + QStringLiteral("/docker/") + m_name->text().trimmed();
}

void ComposeEditor::fitText()
{
    if (m_edit->toPlainText() != m_file.text) return;
    const QString name = m_name->text().trimmed();
    const QString text = QString::fromUtf8(newStackText(name.isEmpty() || !stackNameProblem(name).isEmpty() ? QString() : name, freePort(m_d.host())));
    if (text == m_file.text) return;
    m_file.text = text;
    m_edit->setPlainText(text);
}

bool ComposeEditor::changed() const { return m_read && !m_edit->isReadOnly() && m_edit->toPlainText() != m_file.text; }
bool ComposeEditor::knownBad() const { return !m_badText.isEmpty() && m_badText == m_edit->toPlainText(); }

void ComposeEditor::tell(const QString& text, const char* tone) { say(m_note, text, tone); }

void ComposeEditor::setBusy(const QString& why)
{
    m_busy = why;
    showButtons();
}

void ComposeEditor::showButtons()
{
    QString why = !m_busy.isEmpty() ? m_busy : !m_read ? QStringLiteral("The file couldn't be read.") : !m_d.locked().isEmpty() ? m_d.locked() : m_edit->isReadOnly() ? QStringLiteral("Your user name on the server may read this file, but not change it.") : QString();
    if (m_new) {
        const QString name = m_name->text().trimmed();
        QString bad = name.isEmpty() ? QString() : stackNameProblem(name);
        if (bad.isEmpty() && !name.isEmpty() && m_d.host().stack(name)) bad = QStringLiteral("There's a stack with that name already.");
        say(m_where, !bad.isEmpty() ? bad : name.isEmpty() ? QStringLiteral("Its folder is made in %1/docker.").arg(m_home) : QStringLiteral("Its folder: %1").arg(folder()), bad.isEmpty() ? "" : "err");
        if (why.isEmpty()) why = name.isEmpty() ? QStringLiteral("Type a name first.") : bad;
    }
    const bool can = m_new || changed();
    m_save->setEnabled(why.isEmpty() && can);
    m_save->setToolTip(!why.isEmpty() ? why : !can ? QStringLiteral("Nothing was changed.") : m_new ? QStringLiteral("Makes the folder and the file. Nothing is started.") : QStringLiteral("The stack goes on as it is until it's started again."));
    m_start->setEnabled(why.isEmpty());
    m_start->setToolTip(!why.isEmpty() ? why : m_new ? QStringLiteral("Makes the folder and the file, and starts what's in it.") : QStringLiteral("Containers whose part of the file changed are made again; the others go on."));
    m_check->setEnabled(m_busy.isEmpty() && m_read);
    m_check->setToolTip(m_check->isEnabled() ? QStringLiteral("Asks Docker whether it understands the file. Nothing is saved or started.") : why);
    // With a mistake in the file, starting it isn't the thing to do.
    const QString look = knownBad() ? QString() : QStringLiteral("primary");
    if (m_start->objectName() != look) {
        m_start->setFixedWidth(m_start->width());      // (it stays as wide, so the others stay where they are)
        m_start->setObjectName(look);
        m_start->style()->unpolish(m_start);
        m_start->style()->polish(m_start);
    }
}

void ComposeEditor::mistake(const QString& text, const QString& why)
{
    m_badText = text;
    m_badWhy = why;
    showButtons();
    tell(why, "err");
    static const QRegularExpression at(QStringLiteral("\\b[Ll]ine (\\d+)"));      // "The file has a mistake near line 5: ..."
    if (const auto m = at.match(why); m.hasMatch() && m_edit->toPlainText() == text) m_edit->mark(m.captured(1).toInt());
}

void ComposeEditor::checkThen(std::function<void()> good)
{
    const QString text = m_edit->toPlainText();
    const QString name = m_new ? m_name->text().trimmed() : m_stack.name;
    if (const QString odd = fileWarning(text, m_d.host(), name); !odd.isEmpty()) return mistake(text, odd);
    setBusy(QStringLiteral("Docker is being asked."));
    tell(QStringLiteral("Asking Docker…"), "");
    QPointer<ComposeEditor> self(this);
    m_d.ask(checkCommand(m_d.host().cli, folder(), m_new ? m_name->text().trimmed().toLower() : m_stack.nameKnown ? m_stack.name : QString(), text.toUtf8()),
            [self, text, good](const DockerHost::Answer& a) {
                if (!self) return;
                self->setBusy(QString());
                if (!a.ran) return self->tell(a.error.isEmpty() ? QStringLiteral("The server didn't answer.") : a.error, "err");
                if (a.code != 0) return self->mistake(text, errorText(QString::fromUtf8(a.out + a.err), self->m_d.profile().user, &self->m_d.host()));
                self->m_badText.clear();
                self->showButtons();
                good();
            });
}

void ComposeEditor::check()
{
    checkThen([this] { tell(QStringLiteral("The file is well formed."), "ok"); });
}

void ComposeEditor::save(bool start)
{
    if (!m_busy.isEmpty() || !m_read) return;
    if (const QString locked = m_d.locked(); !locked.isEmpty()) return tell(locked, "warn");
    if (knownBad()) {
        // It was said what's wrong. Kept as it is only when that's wanted; Docker couldn't start it.
        tsdialogs::sure({m_new ? QStringLiteral("Create It With the Mistake?") : QStringLiteral("Save It With the Mistake?"),
                         m_badWhy.section(QLatin1Char('\n'), 0, 0) + (start ? QStringLiteral("\n\nDocker can't start the stack like this, so the file would only be saved.") : QString()),
                         m_new ? QStringLiteral("Create Anyway") : QStringLiteral("Save Anyway")},
                        [self = QPointer<ComposeEditor>(this)](Tailnet::Done done) {
                            done(true, QString());
                            if (self) self->write(false);
                        }, this, false)->open();
        return;
    }
    checkThen([this, start] { write(start); });
}

void ComposeEditor::write(bool start, bool force)
{
    const QString text = m_edit->toPlainText();
    QPointer<ComposeEditor> self(this);
    if (m_new) {
        Stack s;
        s.name = m_name->text().trimmed();
        s.folder = folder();
        s.files = QStringList{s.folder + QStringLiteral("/compose.yml")};
        setBusy(QStringLiteral("The stack is being created."));
        m_name->setReadOnly(true);
        m_d.change(QStringLiteral("stack:") + s.name, QStringLiteral("Creating %1").arg(s.name), newStackCommand(s.folder, text.toUtf8()), [self, s, text, start](bool ok, const QString& t) {
            if (!self) return;
            self->setBusy(QString());
            if (!ok) {
                self->m_name->setReadOnly(false);
                return self->tell(t, "err");
            }
            // From now on it's a stack like the others, with a file to change.
            self->m_file.text = text;
            self->m_stack = s;
            emit self->made(s.name);
            if (start) return self->start();
            emit self->said(QStringLiteral("%1 is created. Start runs it.").arg(s.name), false);
            self->accept();
        });
        return;
    }
    if (!changed()) {
        if (start) return this->start();
        return m_thenClose ? accept() : tell(QStringLiteral("Nothing was changed."), "");
    }
    if (!m_conn) return;
    struct Wrote {
        core::config::Saved how = core::config::Saved::Failed;
        core::config::OpenFile file;
        QString error;
    };
    setBusy(QStringLiteral("The file is being saved."));
    tell(QStringLiteral("Saving…"), "");
    m_conn->run<Wrote>([file = m_file, text, force](core::SshSession& ssh) {
        Wrote w;
        w.file = file;
        w.how = core::config::save(ssh, &w.file, text, force, &w.error);
        return w;
    }, [self, text, start](const Wrote& w) {
        if (!self) return;
        self->setBusy(QString());
        if (w.how == core::config::Saved::ChangedMeanwhile) {
            self->tell(QStringLiteral("It isn't saved: somebody else changed the file on the server since it was opened."), "warn");
            tsdialogs::sure({QStringLiteral("Replace the Other Version?"), QStringLiteral("Somebody else changed the file on the server since it was opened here. Their version is kept beside it, as %1.")
                                 .arg(core::config::olderVersionOf(self->m_file.path).section(QLatin1Char('/'), -1)), QStringLiteral("Replace")},
                            [self, start](Tailnet::Done done) {
                                done(true, QString());
                                if (self) self->write(start, true);
                            }, self, false)->open();
            return;
        }
        if (w.how == core::config::Saved::Failed) {
            self->m_thenClose = false;
            return self->tell(QStringLiteral("It isn't saved. %1").arg(w.error), "err");
        }
        self->m_file = w.file;
        self->m_file.text = text;
        self->showButtons();
        if (start) return self->start();
        if (self->knownBad()) self->tell(QStringLiteral("Saved, with the mistake: %1").arg(self->m_badWhy.section(QLatin1Char('\n'), 0, 0)), "warn");
        else self->tell(QStringLiteral("Saved. The stack takes it up when it's started again: Save and Start does that."), "ok");
        if (!self->m_thenClose) return;
        emit self->said(QStringLiteral("The file of %1 is saved. The stack takes it up when it's started again.").arg(self->m_stack.name), false);
        self->accept();
    });
}

void ComposeEditor::start()
{
    m_starting = true;
    setBusy(QStringLiteral("The stack is being started."));
    tell(QStringLiteral("Starting %1…").arg(m_stack.name), "accent");
    QPointer<ComposeEditor> self(this);
    emit startWanted(m_stack, [self](bool ok, const QString& text) {
        if (!self) return false;                       // closed meanwhile: the page says how it went
        self->m_starting = false;
        if (ok) {
            self->accept();
            return false;
        }
        const QString why = dockerdialogs::notDone(QStringLiteral("%1 wasn't started.").arg(self->m_stack.name), text);
        if (self->m_new) {                             // its file is there: from now on that one is changed
            self->m_new = false;
            self->m_name->setReadOnly(true);
            self->setWindowTitle(QStringLiteral("File of %1").arg(self->m_stack.name));
            say(self->m_where, self->m_stack.file());
            self->m_save->setText(QStringLiteral("Save"));
            self->m_start->setText(QStringLiteral("Save and Start"));
            struct Read {
                bool ok = false;
                core::config::OpenFile file;
                QString error;
            };
            if (self->m_conn)
                self->m_conn->run<Read>([path = self->m_stack.file()](core::SshSession& ssh) {
                    Read r;
                    r.ok = core::config::open(ssh, path, &r.file, &r.error);
                    return r;
                }, [self](const Read& r) {
                    if (!self || !r.ok) return;
                    self->m_file = r.file;
                    self->showButtons();
                });
        }
        self->setBusy(QString());
        self->tell(why, "err");
        static const QRegularExpression at(QStringLiteral("\\bline (\\d+)"));
        if (const auto m = at.match(why); m.hasMatch()) self->m_edit->mark(m.captured(1).toInt());
        return true;
    });
}

void ComposeEditor::reject()
{
    if (!isVisible() || !changed()) return QDialog::reject();
    if (m_new) {
        tsdialogs::sure({QStringLiteral("Close Without Creating It?"), QStringLiteral("What you wrote here is lost then."), QStringLiteral("Close")}, [self = QPointer<ComposeEditor>(this)](Tailnet::Done done) {
            done(true, QString());
            if (self) self->QDialog::reject();
        }, this, true)->open();
        return;
    }
    // Save, Don't Save, Cancel: as every editor asks.
    auto* d = new AskDialog(QStringLiteral("Save the Changes?"), QStringLiteral("Save"), this);
    d->say(QStringLiteral("The file of %1 has changes that aren't saved.").arg(m_stack.name));
    auto* no = new QPushButton(QStringLiteral("Don't Save"));
    no->setAutoDefault(false);
    if (auto* buttons = d->findChild<QDialogButtonBox*>()) buttons->addButton(no, QDialogButtonBox::DestructiveRole);
    connect(no, &QPushButton::clicked, d, [this, d] {
        d->reject();
        QDialog::reject();
    });
    d->setWork([this](Tailnet::Done done) {
        done(true, QString());
        m_thenClose = true;
        save(false);
    });
    connect(d, &QDialog::rejected, this, [this] { m_thenClose = false; });
    d->open();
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
    m_list->verticalHeader()->setDefaultSectionSize(34);
    m_list->setShowGrid(false);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);      // a click on a row ticks it
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setWordWrap(false);
    m_list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->horizontalHeader()->setStretchLastSection(true);
    m_list->horizontalHeader()->setHighlightSections(false);
    m_list->horizontalHeader()->setSectionsClickable(false);
    m_list->setMinimumHeight(260);
    body()->addWidget(m_list, 1);
    m_empty = new QLabel(m_list->viewport());
    m_empty->setObjectName(QStringLiteral("emptyText"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* fill = new QVBoxLayout(m_list->viewport());
    fill->addWidget(m_empty);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_all = new QPushButton(QStringLiteral("Tick All"));
    m_none = new QPushButton(QStringLiteral("Tick None"));
    for (QPushButton* b : {m_all, m_none}) b->setAutoDefault(false);
    m_sum = new QLabel;
    row->addWidget(m_sum, 1);
    row->addWidget(m_all);
    row->addWidget(m_none);
    body()->addLayout(row);
    auto tick = [this](bool on) {
        for (int r = 0; r < m_list->rowCount(); ++r) {
            QTableWidgetItem* it = m_list->item(r, 0);
            if (on && it->data(Qt::UserRole + 4).toBool()) continue;           // (never what can't be had again)
            it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
    };
    connect(m_all, &QPushButton::clicked, this, [tick] { tick(true); });
    connect(m_none, &QPushButton::clicked, this, [tick] { tick(false); });
    connect(m_list, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (m_filling || it->column() != 0) return;
        m_ticks.insert(it->data(Qt::UserRole).toString(), it->checkState() == Qt::Checked);
        count();
    });
    // Beside the box, too. (A click into the box itself has changed it by then.)
    connect(m_list, &QTableWidget::cellPressed, this, [this](int r, int) { m_pressed = r < 0 ? -1 : int(m_list->item(r, 0)->checkState()); });
    connect(m_list, &QTableWidget::cellClicked, this, [this](int r, int) {
        QTableWidgetItem* it = m_list->item(r, 0);
        if (it && int(it->checkState()) == m_pressed) it->setCheckState(it->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
        m_pressed = -1;
    });
    connect(&d, &DockerHost::sizesChanged, this, &CleanDialog::fill);
    connect(&d, &DockerHost::changed, this, &CleanDialog::fill);
    resize(880, 520);
    this->fill();
    if (!d.sizes().ok) d.measure();
}

void CleanDialog::fill()
{
    const QList<Leftover> all = leftovers(m_d.host(), m_d.sizes());
    m_filling = true;
    m_list->setRowCount(int(all.size()));
    for (int r = 0; r < all.size(); ++r) {
        const Leftover& one = all.at(r);
        const QString key = QStringLiteral("%1:%2").arg(int(one.kind)).arg(one.id);
        auto cell = [&](int c, const QString& text) {
            QTableWidgetItem* it = m_list->item(r, c);
            if (!it) m_list->setItem(r, c, it = new QTableWidgetItem);
            it->setFlags(Qt::ItemIsEnabled);
            if (it->text() != text) it->setText(text);
            it->setToolTip(text);
            return it;
        };
        QTableWidgetItem* name = cell(0, one.text);
        name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        name->setData(Qt::UserRole, key);
        name->setData(Qt::UserRole + 1, int(one.kind));
        name->setData(Qt::UserRole + 2, one.id);
        name->setData(Qt::UserRole + 3, one.size);
        name->setData(Qt::UserRole + 4, one.forGood);
        name->setCheckState(m_ticks.value(key, one.usual) ? Qt::Checked : Qt::Unchecked);
        cell(1, leftoverText(one.kind));
        cell(2, one.size >= 0 ? core::fmt::size(one.size) : QStringLiteral("–"));
        cell(3, one.note)->setForeground(one.forGood ? color("warn") : color("muted"));
    }
    m_list->resizeColumnsToContents();
    m_list->setColumnWidth(0, qBound(200, m_list->columnWidth(0) + 12, 340));
    for (const int c : {1, 2}) m_list->setColumnWidth(c, m_list->columnWidth(c) + 12);
    m_empty->setText(!all.isEmpty() ? QString() : m_d.measuring() ? QStringLiteral("Looking for what nothing uses any more…") : QStringLiteral("There's nothing to clean up."));
    m_empty->setVisible(all.isEmpty());
    // Nothing to tick: no heads, no buttons for it, and what is left to do is to close the window.
    const bool nothing = all.isEmpty() && !m_d.measuring();
    m_list->horizontalHeader()->setVisible(!nothing);
    for (QWidget* w : QList<QWidget*>{m_all, m_none, okButton()}) w->setVisible(!nothing);
    if (auto* buttons = findChild<QDialogButtonBox*>())
        if (QPushButton* b = buttons->button(QDialogButtonBox::Cancel)) b->setText(nothing ? QStringLiteral("Close") : QStringLiteral("Cancel"));
    m_filling = false;
    count();
}

void CleanDialog::count()
{
    qint64 bytes = 0;
    int n = 0, can = 0;
    for (int r = 0; r < m_list->rowCount(); ++r) {
        const QTableWidgetItem* it = m_list->item(r, 0);
        const bool on = it->checkState() == Qt::Checked;
        if (!on && !it->data(Qt::UserRole + 4).toBool()) ++can;
        if (!on) continue;
        ++n;
        bytes += qMax<qint64>(0, it->data(Qt::UserRole + 3).toLongLong());
    }
    const bool none = !m_list->rowCount();
    // (images share parts, so what's gained can be less than their sizes together)
    QString sum = none ? QString() : !n ? QStringLiteral("Nothing is ticked.")
                : bytes ? QStringLiteral("%1, up to %2").arg(core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")), core::fmt::size(bytes))
                        : core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items"));
    if (!none && m_d.measuring()) sum += QStringLiteral("  ·  still looking for what's left over from building images…");
    m_sum->setText(sum);
    m_all->setEnabled(can > 0);
    m_all->setToolTip(none ? QStringLiteral("There's nothing to tick.") : can ? QStringLiteral("All but what can't be had again.") : QStringLiteral("All that can be had again is ticked."));
    m_none->setEnabled(n > 0);
    m_none->setToolTip(n ? QString() : QStringLiteral("Nothing is ticked."));
    setReady(n > 0, none ? QStringLiteral("There's nothing to clean up.") : QStringLiteral("Nothing is ticked."));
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
// The small ones

namespace dockerdialogs {

QString notDone(const QString& bad, const QString& reason)
{
    if (bad.isEmpty() || reason.isEmpty()) return bad + reason;
    return bad + (reason.startsWith(QLatin1String("Docker says")) ? QLatin1Char('\n') : QLatin1Char(' ')) + reason;
}

namespace {

class NameDialog : public AskDialog {
public:
    NameDialog(const NameAsk& n, QWidget* parent) : AskDialog(n.title, n.okText, parent), m_ask(n)
    {
        m_field = new QLineEdit(n.start);
        m_field->setPlaceholderText(n.example);
        m_field->setAccessibleName(n.label);
        m_field->selectAll();
        m_line = row(form(), n.label, m_field);
        connect(m_field, &QLineEdit::textChanged, this, [this] { look(); });
        look();
        resize(500, sizeHint().height());
        m_field->setFocus();
    }
    void accept() override
    {
        if (m_busy || !okButton()->isEnabled()) return;
        m_busy = true;
        m_field->setReadOnly(true);
        setReady(false, QStringLiteral("One moment…"));
        ::say(m_line, QStringLiteral("Asking Docker…"));
        m_ask.work(typed(), [self = QPointer<NameDialog>(this)](bool ok, const QString& text) {
            if (!self) return;
            self->m_busy = false;
            self->m_field->setReadOnly(false);
            if (ok) {
                emit self->worked(text);
                return self->QDialog::accept();
            }
            self->look();
            ::say(self->m_line, text.isEmpty() ? QStringLiteral("That didn't work.") : text, "err");
            self->m_field->setFocus();
        });
    }

private:
    QString typed() const { return m_field->text().trimmed(); }
    void look()
    {
        const QString now = typed();
        const bool same = !now.isEmpty() && now == m_ask.start;              // (its own name isn't an error)
        const QString bad = now.isEmpty() || same || !m_ask.problem ? QString() : m_ask.problem(now);
        ::say(m_line, bad.isEmpty() ? m_ask.about : bad, bad.isEmpty() ? "" : "err");
        setReady(!now.isEmpty() && !same && bad.isEmpty(), now.isEmpty() ? QStringLiteral("Type a name first.") : same ? QStringLiteral("That's its name already.") : bad);
    }
    NameAsk m_ask;
    QLineEdit* m_field;
    QLabel* m_line;
    bool m_busy = false;
};

QScrollArea* scrolled(QWidget* inner)
{
    auto* s = new ScrollArea;
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setWidget(inner);
    s->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    return s;
}

// Enter in the field where a volume's name is typed: it deletes once the name is right, and says so otherwise.
class EnterKey : public QObject {
public:
    EnterKey(QLineEdit* e, std::function<void()> run) : QObject(e), m_run(std::move(run)) { e->installEventFilter(this); }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() != QEvent::KeyPress) return QObject::eventFilter(o, e);
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key != Qt::Key_Return && key != Qt::Key_Enter) return QObject::eventFilter(o, e);
        m_run();
        return true;
    }

private:
    std::function<void()> m_run;
};

}  // namespace

AskDialog* name(const NameAsk& n, QWidget* parent) { return new NameDialog(n, parent); }

QDialog* details(DockerHost& d, const Container& c, QWidget* parent)
{
    using Facts = QList<QPair<QString, QString>>;
    auto* w = new QDialog(parent);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setWindowTitle(c.name);
    auto* v = new QVBoxLayout(w);
    v->setSpacing(12);
    auto* tabs = new QTabWidget;
    v->addWidget(tabs, 1);
    auto page = [](QVBoxLayout** in) {
        auto* p = new QWidget;
        *in = new QVBoxLayout(p);
        (*in)->setContentsMargins(4, 12, 4, 4);
        (*in)->setSpacing(10);
        return p;
    };

    QVBoxLayout* av = nullptr;
    QWidget* about = page(&av);
    auto* facts = new FactGrid;
    Facts all{{QStringLiteral("Name"), c.name}};
    all += core::docker::facts(c, d.host());
    const QString tone = stateTone(c);
    facts->set(all, {{QStringLiteral("Status"), tone == QLatin1String("idle") ? QString() : tone}, {QStringLiteral("Health"), c.unhealthy() ? QStringLiteral("warn") : QString()}, {QStringLiteral("Why"), QStringLiteral("err")}});
    av->addWidget(facts);
    av->addStretch(1);
    tabs->addTab(scrolled(about), QStringLiteral("About"));

    QVBoxLayout* vv = nullptr;
    QWidget* variables = page(&vv);
    auto* note = muted(QStringLiteral("Reading…"));
    vv->addWidget(note);
    auto* showAll = new QCheckBox(QStringLiteral("Show Passwords and Keys"));
    showAll->hide();
    vv->addWidget(showAll);
    auto* list = new FactGrid;
    vv->addWidget(list);
    vv->addStretch(1);
    tabs->addTab(scrolled(variables), QStringLiteral("Variables"));
    // What each tab shows, as text for Copy.
    struct Shown {
        QStringList text = QStringList(3);
    };
    auto shown = std::make_shared<Shown>();
    auto lines = [](const Facts& f, const char* between) {
        QStringList l;
        for (const auto& one : f) l << one.first + QLatin1String(between) + one.second;
        return l.join(QLatin1Char('\n'));
    };
    shown->text[0] = lines(all, ": ");
    QPointer<QDialog> self(w);
    d.ask(variablesCommand(d.host().cli, c.id), [self, note, list, showAll, shown, lines](const DockerHost::Answer& a) {
        if (!self) return;
        const QList<Variable> vars = parseVariables(a.out);
        say(note, !a.good() ? errorText(QString::fromUtf8(a.out + a.err)) : vars.isEmpty() ? QStringLiteral("It has none.") : QStringLiteral("What the container was told when it was created. They're changed in the stack's file."), a.good() ? "" : "err");
        auto fill = [list, vars, shown, lines](bool open) {
            Facts f;
            for (const Variable& one : vars) f << qMakePair(one.name, one.secret && !open ? QStringLiteral("••••••••") : one.value);
            list->set(f);
            shown->text[1] = lines(f, "=");
        };
        fill(false);
        showAll->setVisible(std::any_of(vars.begin(), vars.end(), [](const Variable& one) { return one.secret; }));
        QObject::connect(showAll, &QCheckBox::toggled, list, fill);
    });

    auto* raw = new QPlainTextEdit;
    readable(raw);
    raw->setReadOnly(true);
    raw->setPlaceholderText(QStringLiteral("Reading…"));
    QVBoxLayout* rv = nullptr;
    QWidget* rawPage = page(&rv);
    rv->addWidget(muted(QStringLiteral("Everything Docker knows about it, passwords included.")));
    rv->addWidget(raw, 1);
    tabs->addTab(rawPage, QStringLiteral("Everything"));
    QObject::connect(tabs, &QTabWidget::currentChanged, w, [&d, id = c.id, self, raw](int i) {
        if (i != 2 || !raw->toPlainText().isEmpty()) return;
        d.ask(detailsCommand(d.host().cli, id), [self, raw](const DockerHost::Answer& a) {
            if (self) raw->setPlainText(QString::fromUtf8(a.good() ? a.out : a.out + a.err));
        });
    });

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* copied = muted();
    auto* copy = new QPushButton(QStringLiteral("Copy All"));
    copy->setToolTip(QStringLiteral("What this tab shows, as text."));
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setDefault(true);
    copy->setAutoDefault(false);
    row->addWidget(copied, 1);
    row->addWidget(copy);
    row->addWidget(close);
    v->addLayout(row);
    QObject::connect(copy, &QPushButton::clicked, w, [tabs, raw, shown, copied] {
        const int i = tabs->currentIndex();
        const QString text = i == 2 ? raw->toPlainText() : shown->text.value(i);
        if (!text.isEmpty()) QApplication::clipboard()->setText(text);
        say(copied, text.isEmpty() ? QStringLiteral("There's nothing to copy.") : QStringLiteral("Copied."), text.isEmpty() ? "warn" : "ok");
        QTimer::singleShot(2500, copied, [copied] { copied->clear(); });
    });
    QObject::connect(close, &QPushButton::clicked, w, &QDialog::reject);
    w->resize(640, 600);
    close->setFocus();
    return w;
}

AskDialog* removeVolume(const Volume& volume, std::function<void()> work, QWidget* parent)
{
    const core::ts::Ask ask = askRemove(volume);
    auto* d = new AskDialog(ask.title, ask.yes, parent, true);
    d->say(ask.text);
    const QString name = volume.nameless() ? volume.name.left(12) : volume.name;
    auto* label = new QLabel(QStringLiteral("Type %1 to be sure it's the right one.").arg(name));
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    auto* e = new QLineEdit;
    e->setPlaceholderText(name);
    auto* line = muted();
    line->setMinimumHeight(line->fontMetrics().lineSpacing());
    auto* v = new QVBoxLayout;
    v->setSpacing(6);
    v->addWidget(label);
    v->addWidget(e);
    v->addWidget(line);
    d->body()->addLayout(v);
    for (QPushButton* b : d->findChildren<QPushButton*>())        // Enter belongs to the field here
        if (b != d->okButton()) {
            b->setDefault(false);
            b->setAutoDefault(false);
        }
    auto check = [d, e, line, name] {
        line->clear();
        d->setReady(e->text().trimmed() == name, QStringLiteral("Type its name first: %1.").arg(name));
    };
    QObject::connect(e, &QLineEdit::textChanged, d, check);
    check();
    new EnterKey(e, [d, line, name] {
        if (d->okButton()->isEnabled()) return d->accept();
        say(line, QStringLiteral("That isn't its name, so nothing was deleted."), "err");
    });
    d->setWork([work](Tailnet::Done done) {
        done(true, QString());
        work();
    });
    e->setFocus();
    return d;
}

}  // namespace dockerdialogs
