#include "MediaInfoDialog.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "MediaProbe.h"
#include "Tools.h"
#include "WrapRow.h"
#include "core/Format.h"
#include "core/Jellyfin.h"
#include "core/LibraryCheck.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>
#include <utility>

namespace media = core::media;
namespace check = core::check;

namespace {

constexpr int kTrackRow = 28, kDeviceRow = 29;

QLabel* named(const QString& text, const char* name)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(QLatin1String(name));
    return l;
}

QTableWidget* table(const QStringList& headings, int row)
{
    auto* t = new QTableWidget(0, int(headings.size()));
    t->setHorizontalHeaderLabels(headings);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    t->horizontalHeader()->setHighlightSections(false);
    t->horizontalHeader()->setSectionsClickable(false);
    t->verticalHeader()->hide();
    t->verticalHeader()->setMinimumSectionSize(20);
    t->verticalHeader()->setDefaultSectionSize(row);
    t->setShowGrid(false);
    t->setWordWrap(false);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->setFocusPolicy(Qt::NoFocus);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    t->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->setTextElideMode(Qt::ElideRight);
    return t;
}

int heightOf(const QTableWidget* t, int row)
{
    return t->horizontalHeader()->sizeHint().height() + t->rowCount() * row + 2 * t->frameWidth() + 4;
}

// A track's own name, where it says more than its language does.
QString titleOf(const media::Track& t)
{
    if (t.s.title.isEmpty() || t.kind == media::Track::Picture || t.kind == media::Track::Cover) return {};
    return t.s.title.compare(media::languageOf(t), Qt::CaseInsensitive) == 0 ? QString() : t.s.title;
}

}  // namespace

MediaInfoDialog::MediaInfoDialog(const QString& name, QWidget* parent) : QDialog(parent), m_name(name)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("mediaInfo"));
    setWindowTitle(QStringLiteral("Media Info: %1").arg(name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(0);

    m_content = new QWidget;
    auto* c = new QVBoxLayout(m_content);
    c->setContentsMargins(0, 0, 0, 0);
    c->setSpacing(0);
    m_facts = new QWidget;
    c->addWidget(m_facts);
    c->addSpacing(12);
    m_tracks = table({QStringLiteral("Track"), QStringLiteral("Language"), QStringLiteral("What It Is"), QStringLiteral("Bit Rate")}, kTrackRow);
    m_tracks->setAccessibleName(QStringLiteral("Tracks"));
    m_tracks->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tracks->setMinimumHeight(110);
    c->addWidget(m_tracks, 100);
    m_playsTitle = named(QStringLiteral("PLAYS DIRECTLY ON"), "cardTitle");
    c->addSpacing(13);
    c->addWidget(m_playsTitle);
    c->addSpacing(7);
    m_plays = table({QStringLiteral("Device"), QStringLiteral("Picture"), QStringLiteral("Sound"), QStringLiteral("Subtitles")}, kDeviceRow);
    m_plays->setAccessibleName(QStringLiteral("Plays Directly On"));
    m_plays->setIconSize({16, 16});
    c->addWidget(m_plays);
    c->addStretch(1);
    v->addWidget(m_content, 1);

    m_instead = new QWidget;
    auto* w = new QVBoxLayout(m_instead);
    w->setContentsMargins(0, 0, 0, 0);
    w->setSpacing(14);
    w->addStretch();
    m_message = named({}, "muted");
    m_message->setWordWrap(true);
    m_message->setAlignment(Qt::AlignCenter);
    w->addWidget(m_message);
    m_action = new QPushButton;
    connect(m_action, &QPushButton::clicked, this, [this] {
        if (const auto f = m_pressed) f();
    });
    w->addWidget(m_action, 0, Qt::AlignHCenter);
    w->addStretch();
    v->addWidget(m_instead, 1);

    v->addSpacing(16);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(9);
    m_copy = new QPushButton(QStringLiteral("Copy as Text"));
    m_copy->setToolTip(QStringLiteral("Everything in this window and the chapters' names (Ctrl+C)"));
    m_convert = new QPushButton(QStringLiteral("Convert…"));
    m_convert->hide();
    m_said = named({}, "muted");
    auto* shut = new QPushButton(QStringLiteral("Close"));
    shut->setMinimumWidth(88);
    shut->setDefault(true);
    foot->addWidget(m_copy);
    foot->addWidget(m_convert);
    foot->addWidget(m_said);
    foot->addStretch();
    foot->addWidget(shut);
    v->addLayout(foot);
    const auto copy = [this] {
        if (!m_shown) return;
        QApplication::clipboard()->setText(asText());
        m_said->setText(QStringLiteral("Copied."));
        QTimer::singleShot(2500, m_said, [this] { m_said->clear(); });
    };
    connect(m_copy, &QPushButton::clicked, this, copy);
    connect(new QShortcut(QKeySequence::Copy, this), &QShortcut::activated, this, copy);
    connect(m_convert, &QPushButton::clicked, this, [this] {
        if (const auto f = m_doConvert) {
            QDialog::close();
            f();
        }
    });
    connect(shut, &QPushButton::clicked, this, &QDialog::close);
    shut->setFocus();
    resize(parent ? qMin(852, qMax(420, parent->window()->width() - 40)) : 852, 420);
    setWaiting();
}

void MediaInfoDialog::setWaiting(const QString& text)
{
    setProblem(text);
    m_failed = false;
}

void MediaInfoDialog::setProblem(const QString& why, const QString& button, std::function<void()> pressed)
{
    m_shown = false;
    m_failed = true;
    m_message->setText(why);
    m_action->setText(button);
    m_action->setVisible(!button.isEmpty());
    m_pressed = std::move(pressed);
    m_content->hide();
    m_instead->show();
    m_copy->setEnabled(false);
    m_convert->setEnabled(false);
}

void MediaInfoDialog::setConvert(std::function<void()> f, const QString& why)
{
    m_doConvert = std::move(f);
    m_noConvert = why;
    m_convert->setVisible(bool(m_doConvert));
    m_convert->setEnabled(m_shown && why.isEmpty());
    m_convert->setToolTip(why.isEmpty() ? QStringLiteral("Makes a file of it that plays on most devices. What it will be and how long it takes is shown first.") : why);
}

QString MediaInfoDialog::asText() const { return m_shown ? media::asText(m_info, m_name) : QString(); }

QString MediaInfoDialog::message() const { return m_shown ? QString() : m_message->text(); }

void MediaInfoDialog::setInfo(const media::Info& i)
{
    m_info = i;
    if (!i.ok()) {
        setProblem(i.why);
        return;
    }
    m_shown = true;
    fill();
    m_instead->hide();
    m_content->show();
    m_copy->setEnabled(true);
    m_convert->setEnabled(m_noConvert.isEmpty());
    fitTables();
    // As high as what is in it, once; a very long list of tracks scrolls.
    const int most = parentWidget() ? qMax(360, parentWidget()->window()->height() - 60) : 720;
    layout()->activate();
    const int need = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : layout()->totalSizeHint().height();
    resize(width(), qMin(most, need + qMax(0, m_tracks->maximumHeight() - m_tracks->sizeHint().height())));   // (its hint isn't its content's height)
}

void MediaInfoDialog::fill()
{
    // The facts, side by side; in a narrow window in two lines.
    delete m_facts->layout();
    qDeleteAll(m_facts->findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    auto* row = new WrapRow(26);
    row->setContentsMargins(0, 0, 0, 0);
    m_facts->setLayout(row);
    for (const auto& [label, value] : media::facts(m_info)) {
        auto* one = new QWidget;
        auto* h = new QHBoxLayout(one);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        h->addWidget(named(label, "muted"));
        h->addWidget(named(value, "value"));
        one->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        if (label == QLatin1String("Chapters")) {
            QStringList l;
            for (const media::Chapter& c : std::as_const(m_info.chapters)) {
                if (l.size() == 30) {
                    l << QStringLiteral("…");
                    break;
                }
                l << QStringLiteral("%1  %2").arg(core::fmt::length(c.at), c.name.isEmpty() ? QStringLiteral("Chapter %1").arg(l.size() + 1) : c.name);
            }
            one->setToolTip(l.join(QLatin1Char('\n')));
        }
        row->addWidget(one);
    }

    const QString dash = QStringLiteral("–");
    m_tracks->setRowCount(0);
    m_tracks->setRowCount(int(m_info.tracks.size()));
    int r = 0;
    for (const media::Track& t : std::as_const(m_info.tracks)) {
        const bool plain = t.kind == media::Track::Picture || t.kind == media::Track::Cover;
        const qint64 rate = t.kind == media::Track::Picture && t.s.bitRate <= 0 ? media::pictureRate(m_info) : t.s.bitRate;
        const QString own = titleOf(t);
        QStringList cells{media::trackName(t), plain && t.s.language.isEmpty() ? QString() : media::languageOf(t), media::trackText(m_info, t), core::jelly::rate(rate)};
        if (!own.isEmpty()) cells[2] += QStringLiteral(", “%1”").arg(own);
        for (int c = 0; c < cells.size(); ++c) {
            auto* it = new QTableWidgetItem(cells.at(c).isEmpty() ? dash : cells.at(c));
            if (cells.at(c).isEmpty()) it->setForeground(dash::tone(palette(), QStringLiteral("muted")));
            if (c == 2) it->setToolTip(cells.at(2));
            m_tracks->setItem(r, c, it);
        }
        ++r;
    }

    const QList<check::Plays> all = m_info.plays();
    m_plays->setRowCount(0);
    m_plays->setRowCount(int(all.size()));
    r = 0;
    for (const check::Plays& p : all) {
        auto* name = new QTableWidgetItem(check::deviceName(p.device));
        name->setToolTip(check::deviceTip(p.device));
        m_plays->setItem(r, 0, name);
        int c = 1;
        for (const check::Fit& f : {p.picture, p.sound, p.subtitles}) {
            auto* it = new QTableWidgetItem(f.how == check::Fit::None ? dash : f.text);
            const QColor color = dash::tone(palette(), f.how == check::Fit::None ? QStringLiteral("muted") : f.how == check::Fit::Yes ? QStringLiteral("ok") : QStringLiteral("warn"));
            it->setForeground(color);
            if (f.how != check::Fit::None) it->setIcon(icons::icon(f.how == check::Fit::Yes ? QStringLiteral("check") : QStringLiteral("alert"), color, 16));
            it->setToolTip(f.how == check::Fit::No ? QStringLiteral("%1. Jellyfin converts it while it plays, which is a lot of work for the server.").arg(f.text) : f.how == check::Fit::Note ? QStringLiteral("%1. Only while they are turned on.").arg(f.text) : QString());
            m_plays->setItem(r, c++, it);
        }
        ++r;
    }
    m_playsTitle->setVisible(!all.isEmpty());
    m_plays->setVisible(!all.isEmpty());
}

void MediaInfoDialog::fitTables()
{
    // As wide as their words at least; what is over goes to What It Is, and to the last column.
    const auto wide = [](QTableWidget* t, int c, int least) {
        const QFontMetrics heading(t->horizontalHeader()->font());
        int w = qMax(least, heading.horizontalAdvance(t->horizontalHeaderItem(c)->text()) + 30);
        for (int r = 0; r < t->rowCount(); ++r)
            if (const QTableWidgetItem* it = t->item(r, c)) w = qMax(w, t->fontMetrics().horizontalAdvance(it->text()) + (it->icon().isNull() ? 22 : 46));
        t->setColumnWidth(c, w);
    };
    const bool narrow = width() < 700;
    wide(m_tracks, 0, narrow ? 80 : 102);
    wide(m_tracks, 1, narrow ? 80 : 132);
    wide(m_tracks, 3, narrow ? 90 : 140);
    for (int c = 0; c < 3; ++c) wide(m_plays, c, narrow ? 90 : 162);
    m_plays->horizontalHeader()->setStretchLastSection(true);
    m_plays->setFixedHeight(heightOf(m_plays, kDeviceRow));
    m_tracks->setMaximumHeight(heightOf(m_tracks, kTrackRow));
    m_tracks->setMinimumHeight(qMin(110, m_tracks->maximumHeight()));
}

void MediaInfoDialog::changeEvent(QEvent* e)
{
    QDialog::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && m_shown) QTimer::singleShot(0, this, [this] {
        if (m_shown) fill();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// A file of this PC

MediaInfoDialog* MediaInfoDialog::openLocal(const QString& path, Tools* tools, QWidget* parent)
{
    auto* d = new MediaInfoDialog(QFileInfo(path).fileName(), parent);
    d->readLocal(path, tools);
    d->show();
    return d;
}

void MediaInfoDialog::readLocal(const QString& path, Tools* tools)
{
    if (!QFileInfo::exists(path)) {
        setProblem(QStringLiteral("The file isn't there any more."));
        return;
    }
    const QString program = localmedia::program(tools ? tools->paths().ffmpegDir : QString());
    if (!program.isEmpty()) {
        setWaiting();
        QPointer<MediaInfoDialog> self(this);
        localmedia::read(this, program, path, [self](const media::Info& i) {
            if (self) self->setInfo(i);
        });
        return;
    }
    const QString what = QStringLiteral("Looking into films on this PC takes ffmpeg, which isn't here yet. It is the free program that Packrat also downloads videos from YouTube with.");
    if (!tools) {
        setProblem(what);
        return;
    }
    setProblem(what, QStringLiteral("Download ffmpeg"), [this, path, tools] {
        auto done = std::make_shared<QMetaObject::Connection>();
        auto progress = std::make_shared<QMetaObject::Connection>();
        *progress = connect(tools, &Tools::progress, this, [this](const QString& t) { setWaiting(t); });
        *done = connect(tools, &Tools::finished, this, [this, path, tools, done, progress](bool ok, const QString& error) {
            disconnect(*done);
            disconnect(*progress);
            if (ok && !localmedia::program(tools->paths().ffmpegDir).isEmpty()) {
                readLocal(path, tools);
                return;
            }
            if (ok) readLocal(path, tools);                   // (another download was on its way, and this one wasn't in it)
            else setProblem(error, QStringLiteral("Try Again"), [this, path, tools] { readLocal(path, tools); });
        });
        setWaiting(QStringLiteral("Fetching ffmpeg…"));
        if (!tools->busy()) tools->fetchFfmpeg();
    });
}
