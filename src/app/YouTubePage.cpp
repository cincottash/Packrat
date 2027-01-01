#include "YouTubePage.h"

#include "CardSnap.h"
#include "ActivityLog.h"
#include "AppData.h"
#include "Asks.h"
#include "Cards.h"
#include "ChannelChecksDialog.h"
#include "Choices.h"
#include "FileDialogs.h"
#include "FileViews.h"
#include "Jobs.h"
#include "MenuHelp.h"
#include "Net.h"
#include "PageTable.h"
#include "PathField.h"
#include "ProgressCell.h"
#include "ScrollArea.h"
#include "SteadyText.h"
#include "Tools.h"
#include "core/CheckTimes.h"
#include "core/Folders.h"
#include "core/Nfo.h"
#include "core/YtDlpEngine.h"
#include "SettingsDialog.h"
#include "SlidingList.h"
#include "Themes.h"
#include "ThumbPreview.h"
#include "VideoModel.h"
#include "VideoTable.h"
#include "WrapRow.h"
#include "core/Format.h"
#include "core/Naming.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QThread>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLocale>
#include <QStyle>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTime>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <tuple>

using core::Channel;
using core::Status;
using core::Video;

namespace {

const QString kAdd = QStringLiteral("ADD CHANNEL");
const QString kChannels = QStringLiteral("CHANNELS");
const QString kOptions = QStringLiteral("CHANNEL SETTINGS");
const QString kVideos = QStringLiteral("VIDEOS");
const QString kProgress = QStringLiteral("DOWNLOAD PROGRESS");
const QString kActivity = QStringLiteral("ACTIVITY");

constexpr int kTitleWidth = 320;   // the Title column: the other columns and the thumbnail's strip give way before it's narrower
constexpr int kTitleLeast = 240;   // with less than this left for it, the strip isn't kept free
constexpr int kOtherNumber = -1;   // Keep: Other…

enum ChannelRole { IdRole = Qt::UserRole + 1, LineRole, BadgeRole, ToneRole };

// A menu of check marks that stays open when one is clicked (or toggled with Space or Enter), so several can be
// changed in one go. Other items close it as usual.
// A channel in the list: its name, a line about its videos, and a badge at the right (what's left to download).
class ChannelDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override
    {
        const QFontMetrics fm(o.font);
        return QSize(200, fm.lineSpacing() * 2 + 16);
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QPalette& pal = o.palette;
        const QRect r = o.rect.adjusted(3, 2, -3, -2);
        if (const auto* list = qobject_cast<const SlidingList*>(o.widget)) {
            const QListWidgetItem* it = list->itemOf(i);
            if (list->isSliding(it)) return;   // its picture is sliding to this place
            if (list->isDragged(it)) {         // the place the dragged channel lands in
                p->save();
                p->setRenderHint(QPainter::Antialiasing);
                p->setBrush(Qt::NoBrush);
                p->setPen(QPen(pal.color(QPalette::Highlight), 2, Qt::DashLine));
                p->drawRoundedRect(QRectF(r), 6, 6);
                p->restore();
                return;
            }
        }
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool selected = o.state & QStyle::State_Selected;
        if (selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(fileviews::chosenColor(themes::now() ? themes::palette(*themes::now()) : pal));
            p->drawRoundedRect(r, 5, 5);
        } else if (o.state & QStyle::State_MouseOver) {
            QColor c = pal.color(QPalette::Highlight);
            c.setAlphaF(0.22);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
            p->drawRoundedRect(r, 5, 5);
        }
        const QColor text = pal.color(QPalette::Text);
        QColor muted = selected ? text : pal.color(QPalette::PlaceholderText);
        if (selected) muted.setAlphaF(0.75);
        const QFontMetrics fm(o.font);
        const QString badge = i.data(BadgeRole).toString();
        QFont bf = o.font;
        bf.setBold(true);
        const QFontMetrics bfm(bf);
        const bool sign = badge == QStringLiteral("✓");       // (drawn: a letter of another font stood in it)
        const int badgeW = badge.isEmpty() ? 0 : (sign ? 13 : bfm.horizontalAdvance(badge)) + 16;
        const QRect textR = r.adjusted(10, 6, -(12 + badgeW), -6);
        p->setFont(bf);
        p->setPen(text);
        p->drawText(QRect(textR.left(), textR.top(), textR.width(), fm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter,
                    bfm.elidedText(i.data(Qt::DisplayRole).toString(), Qt::ElideRight, textR.width()));
        p->setFont(o.font);
        p->setPen(muted);
        const QStringList lines = i.data(LineRole).toString().split(QLatin1Char('\n'));
        for (int n = 0; n < lines.size() && n < 2; ++n)
            p->drawText(QRect(textR.left(), textR.top() + fm.lineSpacing() * (n + 1), textR.width(), fm.lineSpacing()),
                        Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(lines.at(n), Qt::ElideRight, textR.width()));
        if (!badge.isEmpty()) {
            const QString tone = i.data(ToneRole).toString();
            QColor fg = i.data(Qt::ForegroundRole).value<QColor>();
            if (!fg.isValid()) fg = text;
            QRect b(0, 0, badgeW, bfm.height() + 4);
            b.moveCenter(QPoint(r.right() - 8 - badgeW / 2, r.center().y()));
            QColor bg = fg;
            bg.setAlphaF(0.16);
            p->setPen(Qt::NoPen);
            if (selected) {                              // (the card's color under it, or the badge is lost on the row's)
                p->setBrush(pal.color(QPalette::Base));
                p->drawRoundedRect(b, b.height() / 2.0, b.height() / 2.0);
            }
            p->setBrush(bg);
            p->drawRoundedRect(b, b.height() / 2.0, b.height() / 2.0);
            p->setFont(bf);
            p->setPen(fg);
            if (sign) icons::paint(p, QStringLiteral("check"), QRectF(b.center().x() - 6, b.center().y() - 6, 13, 13), fg);
            else p->drawText(b, Qt::AlignCenter, badge);
            Q_UNUSED(tone);
        }
        p->restore();
    }
};

QString agoText(const QDateTime& t)
{
    if (!t.isValid()) return QStringLiteral("never checked");
    const qint64 s = t.secsTo(QDateTime::currentDateTime());
    if (s < 90) return QStringLiteral("checked just now");
    if (s < 3600) return QStringLiteral("checked %1 min ago").arg(s / 60);
    const qint64 days = t.toLocalTime().date().daysTo(QDate::currentDate());
    if (days <= 0 || s < 6 * 3600) return QStringLiteral("checked %1 h ago").arg(s / 3600);
    if (days == 1) return QStringLiteral("checked yesterday");
    return QStringLiteral("checked %1 days ago").arg(days);
}

QString few(qint64 n) { return core::fmt::countOf(n, QStringLiteral("video"), QStringLiteral("videos")); }

// "17 videos, 2 Shorts and 1 live stream"
QString listed(const QStringList& l)
{
    return l.size() < 2 ? l.join(QString()) : l.mid(0, l.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + l.last();
}

QComboBox* choiceBox(const QList<QPair<QString, QString>>& items)
{
    auto* c = new QComboBox;
    for (const auto& [value, label] : items) c->addItem(label, value);
    return c;
}

void selectData(QComboBox* c, const QString& value)
{
    const int i = c->findData(value);
    c->setCurrentIndex(i < 0 ? 0 : i);
}

// What happens after a download (Tools > YouTube > After Download): "" for nothing.
QString afterWords(const QString& key)
{
    if (key == QLatin1String("quit")) return QStringLiteral(APP_NAME " closes");
    if (key == QLatin1String("sleep")) return QStringLiteral("the computer goes to sleep");
    if (key == QLatin1String("shutdown")) return QStringLiteral("the computer shuts down");
    return {};
}

// A link as wide as its words, so that they begin where the fields above begin (a tool button puts them in the middle of itself).
class LinkButton : public QToolButton {
public:
    using QToolButton::QToolButton;
    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 2, QToolButton::sizeHint().height()}; }
};

}  // namespace

YouTubePage::YouTubePage(Settings& s, core::Engine* engine, Tools* tools, QWidget* parent)
    : Page(parent), m_s(s), m_engine(engine), m_tools(tools)
{
    m_net = new Net(this);
    m_channelsSaveTimer.setSingleShot(true);
    m_channelsSaveTimer.setInterval(800);
    connect(&m_channelsSaveTimer, &QTimer::timeout, this, [this] {
        if (!core::saveChannels(QDir(appdata::folder()).filePath(QStringLiteral("channels.json")), channels()))
            fail(QStringLiteral("Couldn't save the channel list in %1.").arg(QDir::toNativeSeparators(appdata::folder())));
    });
    m_queue = new core::DownloadQueue(engine, this);
    m_queue->setParallel(m_s.parallel);

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_cards = new Cards(s, key(), this);
    connect(m_cards, &Cards::changed, this, &YouTubePage::saveSettingsSoon);
    connect(m_cards, &Cards::toggled, this, [this](const QString& t, bool open) { if (t == kActivity) emit activityToggled(open); });
    m_uiTimer.setInterval(400);
    connect(&m_uiTimer, &QTimer::timeout, this, &YouTubePage::updateProgress);
    connect(&m_autoCheckTimer, &QTimer::timeout, this, &YouTubePage::checkAsInSettings);
    m_dueTimer.setInterval(20000);
    connect(&m_dueTimer, &QTimer::timeout, this, &YouTubePage::checkWhatIsDue);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* columns = new QWidget;
    auto* h = new QHBoxLayout(columns);
    gaps::page(h);
    h->addWidget(buildLeft(), 0);
    h->addWidget(buildRight(), 1);
    v->addWidget(columns, 1);
    v->addWidget(buildBottom());
    buildMenus();
    setupCardMover();

    connect(engine, &core::Engine::lookedUp, this, &YouTubePage::onLookedUp);
    connect(engine, &core::Engine::lookUpFailed, this, &YouTubePage::onLookUpFailed);
    connect(engine, &core::Engine::checked, this, &YouTubePage::onChecked);
    connect(engine, &core::Engine::checkFailed, this, &YouTubePage::onCheckFailed);
    connect(m_queue, &core::DownloadQueue::jobStarted, this, &YouTubePage::onJobStarted);
    connect(m_queue, &core::DownloadQueue::jobFinished, this, &YouTubePage::onJobFinished);
    connect(m_queue, &core::DownloadQueue::allDone, this, &YouTubePage::onAllDone);
    connect(m_queue, &core::DownloadQueue::jobRetrying, this, [this](const core::Job& job, const QString& error, int attempt) {
        QString note;
        core::YtDlpEngine::classify(error, &note);
        log(QStringLiteral("“%1” failed (%2). Trying again later (attempt %3 of %4).")
                .arg(job.title, note.isEmpty() ? error : note)
                .arg(attempt + 1)
                .arg(m_s.retries + 1));
        if (Channel* c = channelById(job.channelId))
            if (Video* v = c->find(job.videoId)) v->status = Status::Waiting;
        m_model->setProgress(job.videoId, m_queue->percentOf(job.videoId));   // it goes on from there
        m_model->refreshVideo(job.videoId);
    });
    connect(engine, &core::Engine::progress, this, [this](const QString& id, qint64 done, qint64 total) {
        // (shown with the card Download Progress, at the same moment and with the same number: updateProgress)
        if (total > 0 && !m_uiTimer.isActive()) m_model->setProgress(id, int(done * 100 / total));
    });
    connect(engine, &core::Engine::notice, this, [this](const QString& text) {
        m_banner->setText(text);
        m_banner->show();
        log(text);
    });
    connect(engine, &core::Engine::detail, this, [this](const QString& text) { log(text, true); });
    connect(engine, &core::Engine::detailsFound, this, &YouTubePage::onDetailsFound);
    connect(engine, &core::Engine::detailsDone, this, [this](const QString& channelId, int found) {
        m_detailsTimer.stop();
        applyDetails();
        const Channel* c = channelById(channelId);
        if (c && found > 0) log(QStringLiteral("%1: the lengths and dates of %2 came in.").arg(c->name, core::fmt::countOf(found, QStringLiteral("Short"), QStringLiteral("Shorts"))));
    });
    m_detailsTimer.setSingleShot(true);
    m_detailsTimer.setInterval(600);   // the list is filled in a few times a second, not row by row
    connect(&m_detailsTimer, &QTimer::timeout, this, &YouTubePage::applyDetails);
    // Coming back to the app's window: files deleted or added meanwhile are noticed.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive && isVisible()) refreshFromDisk({}, false);
    });
    connect(m_net, &Net::thumbnailReady, this, [this](const QString& id, const QImage& img) {
        if (m_preview->isVisible() && m_preview->videoId() == id) m_preview->setImage(img);
    });
    if (m_tools) {
        connect(m_tools, &Tools::progress, this, [this](const QString& text) {
            log(text, true);
            m_toolsLine = text;
            updateProgress();
        });
        connect(m_tools, &Tools::finished, this, [this](bool ok, const QString& error) {
            const QList<std::function<void()>> then = m_afterTools;
            m_afterTools.clear();
            m_toolsLine.clear();
            if (auto* yt = qobject_cast<core::YtDlpEngine*>(m_engine)) yt->setTools(m_tools->paths());
            updateProgress();
            if (!ok) {
                logBad(error);
                m_preparing = false;
                // yt-dlp couldn't update itself: carry on with the copy there is. Anything missing: stop here.
                if (!m_tools->missing().isEmpty()) {
                    m_addBtn->setEnabled(true);
                    m_addBtn->setText(QStringLiteral("Add"));
                    m_lookingUp.clear();
                    m_checking.clear();
                    m_startAfterCheck = false;
                    refreshChannelList();
                    updateButtons();
                    if (m_headless) {
                        finishUnattended(2);
                        return;
                    }
                    QMessageBox::warning(this, QStringLiteral("Download Tools"),
                                         error + QStringLiteral("\n\nSettings, YouTube, Download Tools can try again."));
                    return;
                }
            }
            for (const auto& f : then) f();
        });
    }
    applyEngineOptions();

    applyLook();
    if (m_s.autoCheck) m_autoCheckTimer.start(m_s.autoCheckHours * 3600 * 1000);
    m_dueTimer.start();

    if (engine->isSample())
        log(QStringLiteral("Sample channels: they're made up and downloads are simulated. Nothing is downloaded and "
                           "nothing is written to the library folder."));
    updateButtons();
    updateProgress();
}

YouTubePage::~YouTubePage() = default;

QList<Page::Doing> YouTubePage::doing() const
{
    QList<Doing> l;
    if (m_queue->state() == core::DownloadQueue::State::Idle) return l;
    const bool paused = m_queue->state() == core::DownloadQueue::State::Paused;
    const auto& active = m_queue->active();
    if (active.isEmpty()) return {{QStringLiteral("YouTube"), paused ? QStringLiteral("Paused, %1 left").arg(m_queue->remaining()) : QStringLiteral("Starting"), -1, 0}};
    for (const auto& a : active)   // (the speed is all downloads' together)
        l << Doing{QStringLiteral("YouTube"), a.job.title, a.total > 0 ? double(a.done) / double(a.total) : -1, active.size() == 1 && !paused ? m_queue->speed() : 0};
    return l;
}

QString YouTubePage::statusText() const
{
    switch (m_queue->state()) {
    case core::DownloadQueue::State::Running: return QStringLiteral("● Downloading");
    case core::DownloadQueue::State::Paused: return QStringLiteral("● Paused");
    default: return m_checking.isEmpty() ? QStringLiteral("● Ready") : QStringLiteral("● Checking for New Videos");
    }
}

QString YouTubePage::statusTone() const
{
    switch (m_queue->state()) {
    case core::DownloadQueue::State::Running: return QStringLiteral("busy");
    case core::DownloadQueue::State::Paused: return QStringLiteral("warn");
    default: return m_checking.isEmpty() ? QStringLiteral("ok") : QStringLiteral("busy");
    }
}

QString YouTubePage::badge() const
{
    if (m_queue->state() != core::DownloadQueue::State::Idle) return QStringLiteral("↓ %1").arg(m_queue->remaining());
    int left = 0;
    for (const auto& c : m_channels) left += c->toDownload();
    return left > 0 ? core::fmt::count(left) : QString();
}


void YouTubePage::setActivityShown(bool shown) { setCardOpen(kActivity, shown); }
bool YouTubePage::activityShown() const { return m_cards->isOpen(kActivity); }
void YouTubePage::focusSearch()
{
    m_search->setFocus();
    m_search->selectAll();
}
void YouTubePage::selectAll() { m_table->selectAll(); }

// ---------------------------------------------------------------------------------------------------------------
// Building the window

QToolButton* YouTubePage::linkButton(const QString& text)
{
    auto* b = new LinkButton;
    b->setObjectName(QStringLiteral("link"));
    b->setText(text);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

// The cards are the window's shared ones (Cards): a padlock and Hide/Show in the title row, dragged in their column
// or into the other one, the left column's width dragged at its edge.
QFrame* YouTubePage::makeCard(const QString& title, QVBoxLayout** body, QLabel** titleLabel)
{
    return m_cards->make(title, body, titleLabel);
}

void YouTubePage::setCardOpen(const QString& name, bool open, bool save) { m_cards->setOpen(name, open, save); }

void YouTubePage::setupCardMover()
{
    // The list of videos takes most of the spare height, the log and the channel list a part each, wherever they are.
    m_cards->setup(m_leftCol, m_leftScroll->widget(), m_leftScroll, {kAdd, kChannels, kOptions}, &m_s.leftCards,
                   m_rightCol, m_rightWidget, {kVideos, kProgress, kActivity}, &m_s.rightCards, {kVideos, kActivity, kChannels});
}

QWidget* YouTubePage::buildLeft()
{
    auto* col = new CardColumn;
    m_leftCol = new CardStack(col);
    m_leftCol->setContentsMargins(0, 0, 0, 0);
    m_leftCol->setSpacing(gaps::kCards);

    // ADD CHANNEL
    QVBoxLayout* b = nullptr;
    m_leftCol->addWidget(makeCard(kAdd, &b));
    m_urlEdit = new QLineEdit;
    m_urlEdit->setPlaceholderText(QStringLiteral("Paste a Channel Link"));
    m_urlEdit->setClearButtonEnabled(true);
    m_urlEdit->setToolTip(QStringLiteral("A channel's address, such as youtube.com/@name, or just @name."));
    m_addBtn = new QPushButton(QStringLiteral("Add"));
    auto* row = new QHBoxLayout;
    row->addWidget(m_urlEdit, 1);
    row->addWidget(m_addBtn);
    b->addLayout(row);
    m_addNote = new QLabel;
    m_addNote->setWordWrap(true);
    m_addNote->hide();
    b->addWidget(m_addNote);
    connect(m_addBtn, &QPushButton::clicked, this, &YouTubePage::addChannel);
    connect(m_urlEdit, &QLineEdit::returnPressed, this, &YouTubePage::addChannel);
    connect(m_urlEdit, &QLineEdit::textChanged, this, [this] { if (m_lookingUp.isEmpty()) m_addNote->hide(); });

    // CHANNELS
    m_channelsCard = makeCard(kChannels, &b);
    m_leftCol->addWidget(m_channelsCard, 1);
    m_channelList = new SlidingList;   // channels are dragged into order, sliding as Red Dawn's cards do
    m_channelList->setItemDelegate(new ChannelDelegate(m_channelList));
    m_channelList->setMouseTracking(true);
    m_channelList->setMinimumHeight(3 * (m_channelList->fontMetrics().lineSpacing() * 2 + 16) + 10);   // three channels
    m_channelList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_channelList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    b->addWidget(m_channelList, 1);
    connect(m_channelList, &QListWidget::currentRowChanged, this, [this](int) {
        if (const Channel* c = current()) m_s.selectedChannel = c->id;
        saveSettingsSoon();
        showChannel();
    });
    connect(m_channelList, &QListWidget::customContextMenuRequested, this, &YouTubePage::channelMenu);
    connect(m_channelList, &SlidingList::moved, this, [this](int from, int to) {
        if (from < 0 || to < 0 || from >= m_channels.size() || to >= m_channels.size()) return;
        m_channels.move(from, to);
        refreshChannelList();
        selectChannel(to);
        saveChannelsSoon();
        log(QStringLiteral("Moved %1 to place %2.").arg(m_channels.at(to)->name).arg(to + 1), true);
    });

    // CHANNEL SETTINGS
    m_leftCol->addWidget(makeCard(kOptions, &b));
    m_optionsNote = new QLabel(QStringLiteral("Add a channel to choose its options."));
    m_optionsNote->setObjectName(QStringLiteral("muted"));
    m_optionsNote->setWordWrap(true);
    b->addWidget(m_optionsNote);
    m_optionsBody = new QWidget;
    auto* form = new QFormLayout(m_optionsBody);
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_csFolder = new PathField;
    m_csFolder->setPlaceholderText(QStringLiteral("Choose a Folder"));
    m_csFolder->setToolTip(QStringLiteral("The folder Jellyfin reads. The channel gets a folder of its own inside it."));
    auto* choose = new QPushButton(QStringLiteral("Choose…"));
    choose->setToolTip(QStringLiteral("Chooses the folder this channel's videos are saved in."));
    auto* folderBox = new QWidget;   // across the card, as the other pages' folders
    auto* fv = new QVBoxLayout(folderBox);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(6);
    auto* saveTo = new QLabel(QStringLiteral("Save To"));
    saveTo->setBuddy(m_csFolder);
    fv->addWidget(saveTo);
    auto* br = new QHBoxLayout;
    br->setSpacing(8);
    br->addWidget(m_csFolder, 1);
    br->addWidget(choose);
    fv->addLayout(br);
    m_folderNote = new QLabel;
    m_folderNote->setWordWrap(true);
    m_folderNote->setTextFormat(Qt::PlainText);
    m_folderNote->setProperty("tone", QStringLiteral("err"));
    m_folderNote->hide();
    fv->addWidget(m_folderNote);
    form->addRow(folderBox);
    connect(m_csFolder, &QLineEdit::textChanged, this, [this] {
        m_folderNote->hide();   // it was about what stood there before
        channelOptionsChanged();
    });
    connect(m_csFolder, &QLineEdit::editingFinished, this, &YouTubePage::checkFolder);
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Save To"), m_csFolder->text(),
                                                            filedialogs::options(QFileDialog::ShowDirsOnly));
        if (f.isEmpty()) return;
        m_csFolder->setText(QDir::toNativeSeparators(f));
        checkFolder();
    });

    m_csQuality = choiceBox(qualityChoices());
    m_csQuality->setToolTip(QStringLiteral("The highest quality downloaded. A video that has less comes in the best it has."));
    form->addRow(QStringLiteral("Quality"), m_csQuality);
    m_csFormat = choiceBox(formatChoices());
    m_csFormat->setToolTip(QStringLiteral("MKV keeps every quality as it is. MP4 plays on more devices without Jellyfin "
                                          "converting it."));
    form->addRow(QStringLiteral("Format"), m_csFormat);
    m_csNaming = choiceBox({{QStringLiteral("title"), core::naming::namingLabel(QStringLiteral("title"))},
                            {QStringLiteral("tv"), QStringLiteral("TV Episodes")}});
    m_csNaming->setToolTip(QStringLiteral("Video Title: each file is the video's title (the upload date is added only when two "
                                          "videos share a title).\nTV Episodes: the channel is a series, each year a season and "
                                          "each video an episode numbered by its upload date (for a Jellyfin Shows library).\n"
                                          "Videos already downloaded keep their names."));
    form->addRow(QStringLiteral("Naming"), m_csNaming);
    m_csSubs = choiceBox(subtitleChoices());
    m_csSubs->setToolTip(QStringLiteral("Subtitles in this language, when the video has them."));
    form->addRow(QStringLiteral("Subtitles"), m_csSubs);
    m_csSponsors = choiceBox(sponsorChoices());
    m_csSponsors->setToolTip(QStringLiteral("Sponsor segments as marked by SponsorBlock's community: kept, marked as "
                                            "chapters, or cut out of the video."));
    form->addRow(QStringLiteral("Sponsor Segments"), m_csSponsors);
    for (QComboBox* c : {m_csQuality, m_csFormat, m_csNaming, m_csSubs, m_csSponsors})
        connect(c, &QComboBox::currentIndexChanged, this, &YouTubePage::channelOptionsChanged);

    m_csKeep = new QComboBox;
    m_csKeep->setToolTip(QStringLiteral("Every Video: nothing is deleted. Only the Newest…: after a download, older downloaded videos of "
                                        "this channel go from the library folder to the Recycle Bin."));
    form->addRow(QStringLiteral("Keep Videos"), m_csKeep);
    fillKeep(0);
    connect(m_csKeep, &QComboBox::activated, this, &YouTubePage::keepPicked);
    m_asDefault = linkButton(QStringLiteral("Use These for New Channels"));
    m_asDefault->setToolTip(QStringLiteral("Channels added from now on start with these options (also in Settings, YouTube, New Channels)."));
    connect(m_asDefault, &QToolButton::clicked, this, &YouTubePage::useForNewChannels);
    form->addRow(m_asDefault);
    b->addWidget(m_optionsBody);

    m_leftCol->addStretch(0);

    m_leftScroll = new ScrollArea;
    m_leftScroll->setWidget(col);
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFixedWidth(360);
    return m_leftScroll;
}

QWidget* YouTubePage::buildRight()
{
    auto* col = new CardColumn;
    m_rightWidget = col;
    m_rightCol = new CardStack(col);
    m_rightCol->setContentsMargins(0, 0, 0, 0);
    m_rightCol->setSpacing(gaps::kCards);

    // VIDEOS
    QVBoxLayout* b = nullptr;
    m_videosCard = makeCard(kVideos, &b, &m_videosTitle);
    m_rightCol->addWidget(m_videosCard, 4);
    auto* bar = new WrapRow;
    // Include: the chosen channel's kinds of uploads. Kinds left out are hidden and never downloaded.
    m_includeBtn = new QToolButton;
    m_includeBtn->setObjectName(QStringLiteral("tool"));
    m_includeBtn->setPopupMode(QToolButton::InstantPopup);
    m_includeBtn->setToolTip(QStringLiteral("The kinds of uploads this channel includes: shown here and downloaded. Kinds "
                                            "left out are hidden and never downloaded; files already downloaded stay."));
    auto* includeMenu = new menus::StayOpenMenu(m_includeBtn);
    for (const auto& [key, label] : {QPair<QString, QString>{QStringLiteral("video"), QStringLiteral("Videos")},
                                     {QStringLiteral("short"), QStringLiteral("Shorts")},
                                     {QStringLiteral("stream"), QStringLiteral("Live Streams")}}) {
        QAction* a = includeMenu->addAction(label);
        a->setCheckable(true);
        a->setData(key);
        m_includeKinds << a;
        connect(a, &QAction::toggled, this, [this] {
            QStringList kinds;
            for (const QAction* x : std::as_const(m_includeKinds))
                if (x->isChecked()) kinds << x->data().toString();
            setIncluded(kinds);
        });
    }
    includeMenu->addSeparator();
    m_includeOnlyShorts = includeMenu->addAction(QStringLiteral("Shorts Only"), this, [this] { setIncluded({QStringLiteral("short")}); });
    m_includeAll = includeMenu->addAction(QStringLiteral("Everything"), this, [this] {
        setIncluded({QStringLiteral("video"), QStringLiteral("short"), QStringLiteral("stream")});
    });
    m_includeBtn->setMenu(includeMenu);
    bar->addWidget(m_includeBtn);
    auto* uploaded = new QWidget;   // the label stays beside its box
    auto* upl = new QHBoxLayout(uploaded);
    upl->setContentsMargins(0, 0, 0, 0);
    upl->setSpacing(8);
    m_rangeCombo = choiceBox({{QStringLiteral("any"), QStringLiteral("Uploaded: Any Time")},
                              {QStringLiteral("week"), QStringLiteral("Uploaded: Past Week")},
                              {QStringLiteral("month"), QStringLiteral("Uploaded: Past Month")},
                              {QStringLiteral("year"), QStringLiteral("Uploaded: Past Year")}});
    selectData(m_rangeCombo, m_s.uploadedRange);
    upl->addWidget(m_rangeCombo);
    bar->addWidget(uploaded);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search Titles"));
    m_search->setClearButtonEnabled(true);
    bar->addWidget(m_search);
    b->addLayout(bar);

    m_model = new VideoModel(this);
    m_filter = new VideoFilter(this);
    m_filter->setSourceModel(m_model);
    m_filter->setSortRole(VideoModel::SortRole);
    m_filter->setKinds({});   // the chosen channel's Include (showChannel)
    m_filter->setRange(m_s.uploadedRange);
    m_table = new VideoTable;
    m_table->setModel(m_filter);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    // Every column's width can be dragged and its heading moved. The Title column takes what's left of the list's
    // width (less the strip kept for the thumbnail) until its own edge is dragged.
    // In a small window the title gives way first, then the columns that can be missed go: Status stays in view.
    ListColumns cols{QStringLiteral("youtube"), {0, 64, 110, 80, 90, 140}, VideoModel::Title, kTitleLeast, 50, VideoModel::Uploaded,
                     Qt::DescendingOrder};
    cols.goFirst = {VideoModel::Type, VideoModel::Length, VideoModel::Size, VideoModel::Uploaded};
    m_table->setItemDelegateForColumn(VideoModel::State, new progresscell::Delegate(m_table));
    m_table->setColumns(cols, &m_s.tableState, &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, &YouTubePage::saveSettingsSoon);
    applyPreviewRoom();
    m_table->setMinimumHeight(170);
    b->addWidget(m_table, 1);
    m_preview = new ThumbPreview(m_table->viewport());
    m_emptyText = new pagetable::EmptyText(m_table);
    m_table->viewport()->installEventFilter(this);   // keeps the empty text centred

    connect(m_rangeCombo, &QComboBox::currentIndexChanged, this, [this] {
        m_s.uploadedRange = m_rangeCombo->currentData().toString();
        m_filter->setRange(m_s.uploadedRange);
        updateSummary();
        saveSettingsSoon();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) {
        m_filter->setText(t);
        updateSummary();
    });
    connect(m_model, &VideoModel::chosenChanged, this, [this] {
        updateSummary();
        refreshChannelList();
        updateButtons();
        saveChannelsSoon();
    });
    connect(m_table, &VideoTable::hoveredRow, this, &YouTubePage::showPreview);
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(450);
    connect(&m_previewTimer, &QTimer::timeout, this, [this] {
        if (m_table->columnAt(m_pointer.x()) == VideoModel::Title) placePreview(m_table->hoverRow());
    });
    connect(m_table, &VideoTable::toggleRequested, this, &YouTubePage::toggleSelected);
    connect(m_table, &VideoTable::openRequested, this, [this] { openVideo(m_table->currentIndex()); });
    connect(m_table, &QWidget::customContextMenuRequested, this, &YouTubePage::videoMenu);
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        // (a double-click on the check box is two clicks on it)
        if (i.column() == VideoModel::Title && m_pointer.x() < m_table->visualRect(i).left() + 28) return;
        openVideo(i);
    });

    auto* foot = new QHBoxLayout;
    foot->setSpacing(8);
    m_summary = new SteadyLines;
    m_summary->setObjectName(QStringLiteral("muted"));
    foot->addWidget(m_summary, 1);
    foot->addSpacing(4);
    auto* all = m_chooseAll = new QPushButton(QStringLiteral("Choose All"));
    all->setToolTip(QStringLiteral("Chooses every video the list shows now (the filters above decide which)."));
    auto* none = m_chooseNone = new QPushButton(QStringLiteral("Choose None"));
    none->setToolTip(QStringLiteral("Leaves out every video the list shows now. Downloaded files stay where they are."));
    connect(all, &QPushButton::clicked, this, [this] { chooseVisible(true); });
    connect(none, &QPushButton::clicked, this, [this] { chooseVisible(false); });
    foot->addWidget(all);
    foot->addWidget(none);
    b->addLayout(foot);

    // DOWNLOAD PROGRESS
    m_progressCard = makeCard(kProgress, &b);
    m_rightCol->addWidget(m_progressCard, 0);
    m_banner = new QLabel;
    m_banner->setObjectName(QStringLiteral("banner"));
    m_banner->setWordWrap(true);
    m_banner->hide();
    b->addWidget(m_banner);
    m_progPages = new QStackedWidget;
    b->addWidget(m_progPages);
    auto* idlePage = new QWidget;   // nothing runs: how much waits, in the middle of the card
    auto* ip = new QVBoxLayout(idlePage);
    ip->setContentsMargins(0, 0, 0, 0);
    ip->setSpacing(4);
    m_idleTitle = new QLabel;
    m_idleTitle->setAlignment(Qt::AlignCenter);
    m_idleTitle->setWordWrap(true);
    m_idleLine = new QLabel;
    m_idleLine->setObjectName(QStringLiteral("muted"));
    m_idleLine->setAlignment(Qt::AlignCenter);
    m_idleLine->setWordWrap(true);
    ip->addStretch(1);
    ip->addWidget(m_idleTitle);
    ip->addWidget(m_idleLine);
    ip->addStretch(1);
    m_progPages->addWidget(idlePage);
    auto* runPage = new QWidget;
    auto* rp = new QVBoxLayout(runPage);
    rp->setContentsMargins(0, 0, 0, 0);
    rp->setSpacing(8);
    m_progLines = new SteadyLines(m_s.parallel);
    rp->addWidget(m_progLines);
    m_progBar = new QProgressBar;
    m_progBar->setRange(0, 1000);
    m_progBar->setTextVisible(false);
    rp->addWidget(m_progBar);
    auto* stats = new QHBoxLayout;
    stats->setSpacing(12);
    m_progStats = new SteadyLines;
    m_progStats->setObjectName(QStringLiteral("muted"));
    m_progBytes = new QLabel;
    m_progBytes->setObjectName(QStringLiteral("muted"));
    m_progBytes->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    stats->addWidget(m_progStats, 1);
    stats->addWidget(m_progBytes);
    rp->addLayout(stats);
    m_progPages->addWidget(runPage);
    m_progPages->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    // ACTIVITY
    m_activityCard = makeCard(kActivity, &b);
    m_rightCol->addWidget(m_activityCard, 1);
    m_log = new ActivityLog;
    m_log->setMinimumHeight(60);
    b->addWidget(m_log, 1);

    m_rightCol->addStretch(0);
    updateIncludeButton();
    return col;
}

QWidget* YouTubePage::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(10);
    m_checkBtn = new QPushButton(QStringLiteral("Check for New Videos"));
    m_checkBtn->setToolTip(QStringLiteral("Lists every channel's uploads again and adds the new ones."));
    connect(m_checkBtn, &QPushButton::clicked, this, [this] {
        QList<int> all;
        for (int i = 0; i < m_channels.size(); ++i) all << i;
        m_checkByHand = true;
        checkChannels(all);
    });
    h->addWidget(m_checkBtn);
    m_diskBtn = new QPushButton(QStringLiteral("Refresh From Disk"));
    m_diskBtn->setToolTip(QStringLiteral("Looks in the library folder again: videos deleted there are marked Deleted (and left out), "
                                         "videos put there are marked Downloaded. This also happens automatically when the app "
                                         "starts, a channel is chosen, or the app's window is used again."));
    connect(m_diskBtn, &QPushButton::clicked, this, [this] { refreshFromDisk({}, true); });
    h->addWidget(m_diskBtn);
    h->addStretch();
    m_startNote = new QLabel;
    m_startNote->setObjectName(QStringLiteral("muted"));
    m_startNote->setWordWrap(true);   // it can name several channels
    m_startNote->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(m_startNote, 1);
    m_startBtn = new QPushButton(QStringLiteral("Start Download"));
    m_startBtn->setObjectName(QStringLiteral("primary"));
    m_pauseBtn = new QPushButton(QStringLiteral("Pause Download"));
    m_stopBtn = new QPushButton(QStringLiteral("Stop Download"));
    m_stopBtn->setToolTip(QStringLiteral("Ends the download. Videos not downloaded yet stay chosen for the next one."));
    connect(m_startBtn, &QPushButton::clicked, this, &YouTubePage::startDownload);
    connect(m_pauseBtn, &QPushButton::clicked, this, &YouTubePage::pauseDownload);
    connect(m_stopBtn, &QPushButton::clicked, this, &YouTubePage::stopDownload);
    h->addWidget(m_startBtn);
    h->addWidget(m_pauseBtn);
    h->addWidget(m_stopBtn);
    return bar;
}

// The page's commands: Tools > YouTube in the window's menu bar. Shortcuts work only while the page is shown
// (MainWindow enables a page's menu only then).
void YouTubePage::buildMenus()
{
    m_menu = new QMenu(QStringLiteral("&YouTube"), this);
    QMenu* chan = m_menu;
    QAction* add = chan->addAction(QStringLiteral("&Add Channel…"), this, [this] {
        setCardOpen(kAdd, true);
        m_leftScroll->ensureWidgetVisible(m_urlEdit);
        m_urlEdit->setFocus();
        m_urlEdit->selectAll();
    });
    add->setShortcut(QKeySequence::New);
    m_libraryAct = chan->addAction(QStringLiteral("Open &Library Folder"), this, [this] {
        const Channel* c = current();
        openFolder(c && !c->options.folder.isEmpty() ? c->options.folder : m_s.defaults.folder);
    });
    chan->addSeparator();
    auto mirror = [this](QMenu* menu, const QString& text, std::function<QPushButton*()> btn, const QKeySequence& keys = {}) {
        QAction* a = menu->addAction(text);
        if (!keys.isEmpty()) a->setShortcut(keys);
        connect(a, &QAction::triggered, this, [btn] { if (btn()->isEnabled()) btn()->click(); });
        m_buttonActions.append({a, btn});
        return a;
    };
    mirror(chan, QStringLiteral("Check for &New Videos"), [this] { return m_checkBtn; }, QKeySequence(Qt::Key_F5));
    QAction* checkOne = chan->addAction(QStringLiteral("Check &Selected Channel Only"), this, [this] {
        if (currentIndex() < 0) return;
        m_checkByHand = true;
        checkChannels({currentIndex()});
    });
    checkOne->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    m_channelActions << checkOne;
    QAction* times = chan->addAction(QStringLiteral("&Automatic Checks of Channels…"), this, &YouTubePage::openChecks);
    connect(chan, &QMenu::aboutToShow, this, [this, times] { menus::setAvailable(times, !m_channels.isEmpty(), QStringLiteral("Add a channel first.")); });
    mirror(chan, QStringLiteral("&Refresh From Disk"), [this] { return m_diskBtn; }, QKeySequence(Qt::CTRL | Qt::Key_R));
    chan->addSeparator();
    m_channelFolderAct = chan->addAction(QStringLiteral("Open Channel &Folder"), this, [this] {
        const Channel* c = current();
        if (!c) return;
        openFolder(c->options.folder.isEmpty() ? QString() : QDir(c->options.folder).filePath(core::naming::safeName(c->name, 80)));
    });
    m_channelActions << chan->addAction(QStringLiteral("Open Channel on &YouTube"), this, [this] {
        if (const Channel* c = current()) QDesktopServices::openUrl(QUrl(c->url));
    });
    m_copyLinksAct = chan->addAction(QStringLiteral("&Copy Video Links"), this, &YouTubePage::copyLinks);
    m_copyLinksAct->setShortcut(QKeySequence::Copy);
    // Ctrl+C copies the links only in the video list: in a text box it copies the text, as everywhere.
    m_copyLinksAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_table->addAction(m_copyLinksAct);
    chan->addSeparator();
    QAction* up = chan->addAction(QStringLiteral("Move &Up"), this, [this] { moveChannel(currentIndex(), -1); });
    up->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up));
    QAction* down = chan->addAction(QStringLiteral("Move &Down"), this, [this] { moveChannel(currentIndex(), 1); });
    down->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Down));
    m_channelActions << up << down;
    chan->addSeparator();
    m_removeAct = chan->addAction(QStringLiteral("&Remove Channel…"), this, [this] { removeChannel(currentIndex()); });
    // Delete removes the chosen channel while the channel list has the focus (elsewhere Delete is the text box's).
    m_removeAct->setShortcut(QKeySequence(Qt::Key_Delete));
    m_removeAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_channelList->addAction(m_removeAct);
    chan->addSeparator();
    QMenu* dl = chan;
    mirror(dl, QStringLiteral("&Start Download"), [this] { return m_startBtn; }, QKeySequence(QStringLiteral("Ctrl+Return")));
    QAction* pauseAct = mirror(dl, QStringLiteral("&Pause Download"), [this] { return m_pauseBtn; }, QKeySequence(QStringLiteral("Ctrl+P")));
    mirror(dl, QStringLiteral("S&top Download"), [this] { return m_stopBtn; });
    dl->addSeparator();
    m_retryAct = dl->addAction(QStringLiteral("Try &Failed Videos Again"), this, &YouTubePage::retryFailed);
    m_clearStatusAct = dl->addAction(QStringLiteral("C&lear Status"), this, [this] { clearStatuses(selectedSourceRows()); });
    m_clearStatusAct->setToolTip(QStringLiteral("The selected videos' Failed, Unavailable or Deleted goes blank. Downloaded stays."));
    dl->addSeparator();
    QMenu* after = dl->addMenu(QStringLiteral("&After Download"));
    m_afterGroup = new QActionGroup(this);
    for (const auto& [key, label] : {QPair<QString, QString>{QStringLiteral("nothing"), QStringLiteral("Do Nothing")},
                                     {QStringLiteral("quit"), QStringLiteral("Close " APP_NAME)},
                                     {QStringLiteral("sleep"), QStringLiteral("Sleep")},
                                     {QStringLiteral("shutdown"), QStringLiteral("Shut Down")}}) {
        QAction* a = after->addAction(label);
        a->setCheckable(true);
        a->setData(key);
        a->setChecked(m_s.afterDownload == key);
        m_afterGroup->addAction(a);
        const QString k = key;
        connect(a, &QAction::triggered, this, [this, k] {
            m_s.afterDownload = k;
            saveSettingsSoon();
            updateProgress();
            const QString then = afterWords(k);
            tell(then.isEmpty() ? QStringLiteral("After a download, nothing more happens.")
                                : QStringLiteral("After each download, %1. You have 30 seconds to cancel that.").arg(then), QStringLiteral("ok"));
        });
    }
    after->setToolTipsVisible(true);
    // Greyed-out commands say why (hovered); they work again when the menu closes (MainWindow: menus::releaseOnHide).
    connect(chan, &QMenu::aboutToShow, this, [this, up, down, pauseAct] {
        const int i = currentIndex();
        const QString noChannel = whyNoChannel();
        const bool idle = m_queue->state() == core::DownloadQueue::State::Idle;
        for (QAction* a : std::as_const(m_channelActions)) menus::setAvailable(a, i >= 0, noChannel);
        menus::setAvailable(up, i > 0, i < 0 ? noChannel : QStringLiteral("Already at the top of the list."));
        menus::setAvailable(down, i >= 0 && i < m_channels.size() - 1, i < 0 ? noChannel : QStringLiteral("Already at the bottom of the list."));
        menus::setAvailable(m_removeAct, i >= 0 && idle, i < 0 ? noChannel : QStringLiteral("Stop the download first."));
        const Channel* c = current();
        const QString noLibrary = whyNoFolder(nullptr);
        menus::setAvailable(m_libraryAct, noLibrary.isEmpty(), noLibrary);
        menus::setAvailable(m_channelFolderAct, c && whyNoFolder(c).isEmpty(), c ? whyNoFolder(c) : noChannel);
        menus::setAvailable(m_copyLinksAct, c && !selectedSourceRows().isEmpty(),
                            c ? QStringLiteral("Select videos in the list first.") : noChannel);
        m_copyLinksAct->setText(QStringLiteral("&Copy Video Links"));
        for (auto& [act, btn] : m_buttonActions) {
            QPushButton* b = btn();
            QString why;
            if (b == m_checkBtn) why = m_channels.isEmpty() ? QStringLiteral("Add a channel first.") : QStringLiteral("Every channel is being checked.");
            else if (b == m_diskBtn) why = m_channels.isEmpty() ? QStringLiteral("Add a channel first.") : QStringLiteral("Looking in the library folder now.");
            else if (b == m_startBtn) why = !idle ? QStringLiteral("A download is running.") : m_startNote->text().isEmpty() ? b->toolTip() : m_startNote->text();
            else why = QStringLiteral("No download is running.");
            if (why.isEmpty()) why = QStringLiteral("Nothing chosen to download.");
            menus::setAvailable(act, b && b->isEnabled(), why);
        }
        pauseAct->setText(m_queue->state() == core::DownloadQueue::State::Paused ? QStringLiteral("&Resume Download")
                                                                                   : QStringLiteral("&Pause Download"));
        int failed = 0;
        for (const auto& ch : std::as_const(m_channels)) failed += ch->count(Status::Failed);
        menus::setAvailable(m_retryAct, failed > 0 && idle, !idle ? QStringLiteral("Stop the download first.") : QStringLiteral("No failed videos."));
        int clearable = 0;
        if (c)
            for (int r : selectedSourceRows()) {
                const Status s = c->videos.at(r).status;
                clearable += s == Status::Failed || s == Status::Unavailable || s == Status::Deleted;
            }
        menus::setAvailable(m_clearStatusAct, clearable > 0,
                            !c ? noChannel
                               : selectedSourceRows().isEmpty() ? QStringLiteral("Select videos in the list first (Ctrl+A: all of them).")
                                                                : QStringLiteral("None of the selected videos is Failed, Unavailable or Deleted."));
    });
}

void YouTubePage::clearStatuses(const QList<int>& rows)
{
    Channel* c = current();
    if (!c) return;
    int n = 0;
    for (int r : rows)
        if (r >= 0 && r < c->videos.size()) n += core::clearStatus(c->videos[r]);
    if (n == 0) return;
    m_model->refresh();
    updateSummary();
    refreshChannelList();
    updateButtons();
    saveChannelsSoon();
    log(QStringLiteral("%1: status cleared for %2.").arg(c->name, core::fmt::countOf(n, QStringLiteral("video"), QStringLiteral("videos"))));
}

QString YouTubePage::whyNoChannel() const
{
    if (currentIndex() >= 0) return {};
    return m_channels.isEmpty() ? QStringLiteral("Add a channel first.") : QStringLiteral("Choose a channel first.");
}

// c: why that channel's own folder can't be opened; nullptr: why Open Library Folder can't (the chosen channel's
// library folder, or the one in Settings). Empty when it can.
QString YouTubePage::whyNoFolder(const core::Channel* c) const
{
    if (c)
        return c->options.folder.isEmpty()
                   ? QStringLiteral("No library folder chosen for this channel yet: choose one in its Channel Settings.")
                   : m_folderProblems.value(c->options.folder);
    const Channel* cur = current();
    const QString folder = cur && !cur->options.folder.isEmpty() ? cur->options.folder : m_s.defaults.folder;
    return folder.isEmpty() ? QStringLiteral("No folder for downloads chosen yet: choose one in Settings, YouTube, Folder on This PC.") : QString();
}

void YouTubePage::copyLinks()
{
    const Channel* c = current();
    const QList<int> rows = selectedSourceRows();
    if (!c || rows.isEmpty()) return;
    QStringList links;
    for (int r : rows) links << QStringLiteral("https://www.youtube.com/watch?v=") + c->videos.at(r).id;
    QGuiApplication::clipboard()->setText(links.join(QLatin1Char('\n')));
    tell(links.size() == 1 ? QStringLiteral("Copied the video's link.") : QStringLiteral("Copied the links of %1.").arg(few(links.size())), QStringLiteral("ok"));
}

// View > Video Thumbnails on Hover: how this page shows things. (View > Units is the window's: every page uses it.)
void YouTubePage::addViewItems(QMenu* view)
{
    m_thumbsAct = view->addAction(QStringLiteral("Video &Thumbnails on Hover"));
    m_thumbsAct->setCheckable(true);
    m_thumbsAct->setChecked(m_s.showThumbnails);
    connect(m_thumbsAct, &QAction::toggled, this, [this](bool on) {
        m_s.showThumbnails = on;
        if (!on) m_preview->hide();
        applyPreviewRoom();
        saveSettingsSoon();
    });
}

// View > Units changed: sizes and speeds in the units chosen, the speed averaged over the time chosen.
void YouTubePage::unitsChanged()
{
    m_queue->setSpeedWindow(m_s.speedAverageSeconds);
    m_model->setDataUnit(m_s.dataUnit);
    updateSummary();
    refreshChannelList();
    updateProgress();
    Page::unitsChanged();
}

// After a theme change: the colours the page draws itself.
void YouTubePage::applyLook()
{
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
    m_model->setColors(QColor(t.c(QStringLiteral("ok"))), QColor(t.c(QStringLiteral("err"))), QColor(t.c(QStringLiteral("muted"))));
    refreshChannelList();
    updateIncludeButton();   // its width follows the text size
    keepRoomFor(m_pauseBtn, {QStringLiteral("Pause Download"), QStringLiteral("Resume Download")});
    keepRoomFor(m_addBtn, {QStringLiteral("Add"), QStringLiteral("Looking Up…")});
}

bool YouTubePage::eventFilter(QObject* watched, QEvent* e)
{
    if (m_table && watched == m_table->viewport()) {
        switch (e->type()) {
        case QEvent::Resize:
            showPreview(-1);
            break;
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
            m_pointer = static_cast<QMouseEvent*>(e)->position().toPoint();
            if (e->type() != QEvent::MouseMove) showPreview(-1);
            else if (previewFloats()) {
                // Beside the pointer: only while that is on a title, and not in the way of the other columns' tips.
                const bool onTitle = m_table->columnAt(m_pointer.x()) == VideoModel::Title;
                if (!onTitle) showPreview(-1);
                else if (!m_preview->isVisible() && m_s.showThumbnails) m_previewTimer.start();
            }
            break;
        case QEvent::Leave: showPreview(-1); break;
        case QEvent::ToolTip:
            if (m_preview->isVisible() && previewFloats()) return true;   // the preview says it all
            break;
        default: break;
        }
    }
    return Page::eventFilter(watched, e);
}

// ---------------------------------------------------------------------------------------------------------------
// Channels

core::Channel* YouTubePage::current() const
{
    const int i = currentIndex();
    return i >= 0 ? m_channels.at(i).get() : nullptr;
}

int YouTubePage::currentIndex() const
{
    const int i = m_channelList ? m_channelList->currentRow() : -1;
    return i >= 0 && i < m_channels.size() ? i : -1;
}

core::Channel* YouTubePage::channelById(const QString& id) const
{
    for (const auto& c : m_channels)
        if (c->id == id) return c.get();
    return nullptr;
}

void YouTubePage::setChannels(const QList<core::Channel>& channels)
{
    m_channels.clear();
    for (const Channel& c : channels) m_channels << std::make_shared<Channel>(c);
    refreshChannelList();
    int select = 0;
    for (int i = 0; i < m_channels.size(); ++i)
        if (m_channels.at(i)->id == m_s.selectedChannel) select = i;
    selectChannel(m_channels.isEmpty() ? -1 : select);
    updateButtons();
    updateProgress();
    // What changed on disk while the app was closed, and Shorts listed before their details were looked up.
    refreshFromDisk({}, false);
    for (const auto& c : std::as_const(m_channels))
        if (!m_detailsAsked.contains(c->id)) {
            m_detailsAsked.insert(c->id);
            fetchMissingDetails(*c);
        }
}

void YouTubePage::selectChannel(int index)
{
    m_channelList->setCurrentRow(index);
    showChannel();
}

void YouTubePage::goToVideo(const QString& channel, const QString& id)
{
    for (int i = 0; i < int(m_channels.size()); ++i)
        if (m_channels[size_t(i)]->id == channel) selectChannel(i);
    for (const bool all : {false, true}) {
        if (all) {                                         // the search or the Uploaded box leaves it out
            m_search->clear();
            m_rangeCombo->setCurrentIndex(0);
        }
        for (int r = 0; r < m_filter->rowCount(); ++r) {
            const Video* v = m_model->videoAt(m_filter->mapToSource(m_filter->index(r, 0)).row());
            if (!v || v->id != id) continue;
            m_table->selectionModel()->setCurrentIndex(m_filter->index(r, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            m_table->scrollTo(m_filter->index(r, 0), QAbstractItemView::PositionAtCenter);
            m_table->setFocus();
            return;
        }
    }
    tell(QStringLiteral("It isn't in the list any more."), QStringLiteral("warn"));
}

void YouTubePage::refreshChannelList()
{
    if (!m_channelList) return;
    // While a channel is dragged the list's order is only a preview: it is filled again at the drop.
    if (m_channelList->dragging()) return;
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
    const QSignalBlocker block(m_channelList);
    const int keep = m_channelList->currentRow();
    while (m_channelList->count() > m_channels.size()) delete m_channelList->takeItem(m_channelList->count() - 1);
    while (m_channelList->count() < m_channels.size()) m_channelList->addItem(new QListWidgetItem);
    for (int i = 0; i < m_channels.size(); ++i) {
        const Channel& c = *m_channels.at(i);
        QListWidgetItem* it = m_channelList->item(i);
        it->setText(c.name);
        it->setData(IdRole, c.id);
        // Of the kinds the channel includes: the Shorts it leaves out aren't "not downloaded yet".
        int total = 0, done = 0, failed = 0, never = 0;
        for (const Video& v : c.videos) {
            if (!c.options.includes(v.kind)) continue;
            ++total;
            done += v.status == Status::Done;
            never += v.status == Status::Unavailable;   // (nobody can have it any more)
            failed += v.status == Status::Failed && v.chosen;
        }
        it->setData(LineRole, c.videos.isEmpty() ? QStringLiteral("No videos found")
                              : total == 0       ? QStringLiteral("Every video is left out")
                                                 : QStringLiteral("%1 of %2 downloaded").arg(core::fmt::count(done), few(total)));
        const int left = c.toDownload();
        QString badge, tone;
        if (m_checking.contains(c.id)) {
            badge = QStringLiteral("Checking…");
            tone = QStringLiteral("muted");
        } else if (failed > 0 && left == failed) {
            badge = QStringLiteral("%1 Failed").arg(core::fmt::count(failed));
            tone = QStringLiteral("err");
        } else if (left > 0) {
            badge = QStringLiteral("%1 to Go").arg(core::fmt::count(left));
            tone = QStringLiteral("accent");
        } else if (done > 0 && done + never == total) {   // only when everything is there: not when nothing else is chosen
            badge = QStringLiteral("✓");
            tone = QStringLiteral("ok");
        } else if (total > 0 && done == 0) {
            badge = QStringLiteral("None Chosen");
            tone = QStringLiteral("muted");
        }
        it->setData(BadgeRole, badge);
        it->setData(ToneRole, tone);
        it->setData(Qt::ForegroundRole, QColor(t.c(tone.isEmpty() ? QStringLiteral("muted") : tone)));
        QString ago = agoText(c.lastChecked);
        ago[0] = ago[0].toUpper();
        QString tip = c.url + QLatin1Char('\n') + ago + QLatin1Char('.');
        if (left > 0) tip += QStringLiteral("\n%1 to download, about %2.")
                                 .arg(core::fmt::countOf(left, QStringLiteral("video"), QStringLiteral("videos")),
                                      core::fmt::size(c.bytesToDownload(), m_s.dataUnit));
        if (failed > 0) tip += QStringLiteral("\n%1 failed: see the Status column.").arg(core::fmt::countOf(failed, QStringLiteral("video"), QStringLiteral("videos")));
        it->setToolTip(tip);
    }
    if (keep >= 0 && keep < m_channelList->count()) m_channelList->setCurrentRow(keep);
    m_channelList->viewport()->update();
}

void YouTubePage::showChannel()
{
    Channel* c = current();
    showPreview(-1);
    m_model->setChannel(c);
    m_filter->setKinds(c ? c->options.newKinds : QStringList());
    m_videosTitle->setText(c ? kVideos + QStringLiteral(" · ") + c->name.toUpper() : kVideos);
    updateIncludeButton();
    loadChannelOptions();
    updateSummary();
    updateEmptyText();
    if (c) refreshFromDisk({c->id}, false);   // what's in its folder now (files deleted or added outside the app)
}

void YouTubePage::loadChannelOptions()
{
    const Channel* c = current();
    m_optionsBody->setVisible(c != nullptr);
    m_optionsNote->setVisible(c == nullptr);
    if (!c) return;
    m_loadingOptions = true;
    m_csFolder->setText(QDir::toNativeSeparators(c->options.folder));
    selectData(m_csQuality, c->options.quality);
    selectData(m_csFormat, c->options.format);
    selectData(m_csNaming, c->options.naming);
    selectData(m_csSubs, c->options.subtitles);
    selectData(m_csSponsors, c->options.sponsors);
    fillKeep(c->options.keepNewest);
    m_loadingOptions = false;
    const QString bad = m_folderProblems.value(c->options.folder);
    m_folderNote->setText(bad);
    m_folderNote->setVisible(!bad.isEmpty());
}

void YouTubePage::checkFolder()
{
    const Channel* c = current();
    if (!c) return;
    const QString bad = core::folderProblem(c->options.folder);
    if (bad.isEmpty()) m_folderProblems.remove(c->options.folder);
    else m_folderProblems.insert(c->options.folder, bad);
    const QString say = c->options.folder.isEmpty() ? QStringLiteral("Choose a folder: without one, nothing is downloaded.") : bad;
    m_folderNote->setText(say);
    m_folderNote->setVisible(!say.isEmpty());
    updateButtons();
}

bool YouTubePage::canSaveTo(const Channel& c) const { return !c.options.folder.isEmpty() && !m_folderProblems.contains(c.options.folder); }

void YouTubePage::fillKeep(int keep)
{
    const QSignalBlocker quiet(m_csKeep);
    m_csKeep->clear();
    QList<int> numbers = {10, 20, 50, 100};
    if (keep > 0 && !numbers.contains(keep)) numbers << keep;
    std::sort(numbers.begin(), numbers.end());
    m_csKeep->addItem(QStringLiteral("Every Video"), 0);
    for (const int n : std::as_const(numbers))
        m_csKeep->addItem(n == 1 ? QStringLiteral("Only the Newest One") : QStringLiteral("Only the Newest %1").arg(core::fmt::count(n)), n);
    m_csKeep->insertSeparator(m_csKeep->count());
    m_csKeep->addItem(QStringLiteral("Other…"), kOtherNumber);
    m_csKeep->setCurrentIndex(m_csKeep->findData(keep));
}

// The one option that deletes files: asked whenever fewer videos would stay than now, with how many go, and Enter is Cancel.
void YouTubePage::keepPicked()
{
    Channel* c = current();
    if (!c || m_loadingOptions) return;
    const int was = c->options.keepNewest;
    int now = m_csKeep->currentData().toInt();
    if (now == kOtherNumber) {
        const auto number = [](const QString& t) {
            bool ok = false;
            const int n = QLocale::system().toInt(t.trimmed(), &ok);
            return ok && n >= 1 && n <= 100000 ? n : 0;
        };
        const auto typed = asks::name(this, {QStringLiteral("Keep Only the Newest"), QStringLiteral("How many of the newest videos stay?"),
                                             QString::number(was > 0 ? was : 30), QStringLiteral("Set Number"),
                                             QStringLiteral("After each download, older videos of this channel go to the Recycle Bin."), false, false,
                                             [number](const QString& t) { return number(t) > 0 ? QString() : QStringLiteral("Type a whole number, 1 or more."); }});
        now = typed ? number(*typed) : was;
        if (now <= 0) now = was;
    }
    if (now == was) {
        fillKeep(was);
        return;
    }
    if (now > 0 && (was == 0 || now < was)) {
        const int have = c->count(Status::Done);
        const int gone = m_engine->isSample() ? qMax(0, have - now) : int(core::pastNewest(*c, now).size());   // (the samples have no files)
        const QString files = QStringLiteral(" from the library folder to the Recycle Bin, with the subtitles, info files and pictures.");
        const QString more = gone > 0 ? QStringLiteral("After the next download, %1 of its %2 downloaded videos %3%4 From then on, each new video replaces the oldest one.")
                                            .arg(core::fmt::count(gone), core::fmt::count(have), gone == 1 ? QStringLiteral("goes") : QStringLiteral("go"), files)
                                      : QStringLiteral("No video is removed yet. Once there are more than that, each new one replaces the oldest, which goes%1").arg(files);
        if (!asks::sure(this, {now == 1 ? QStringLiteral("Keep only the newest video of %1?").arg(c->name)
                                        : QStringLiteral("Keep only the newest %1 videos of %2?").arg(core::fmt::count(now), c->name),
                               more, now == 1 ? QStringLiteral("Keep Only One") : QStringLiteral("Keep Only %1").arg(core::fmt::count(now)), true,
                               QStringLiteral("Keep Only the Newest")})) {
            fillKeep(was);
            return;
        }
    }
    c->options.keepNewest = now;
    fillKeep(now);
    channelOptionsChanged();
    log(now == 0 ? QStringLiteral("%1: every video stays.").arg(c->name) : QStringLiteral("%1: only the newest %2 from now on.").arg(c->name, few(now)));
}

void YouTubePage::useForNewChannels()
{
    const Channel* c = current();
    if (!c) return;
    const core::ChannelOptions before = m_s.defaults;
    m_s.defaults = c->options;
    if (c->options.folder.isEmpty()) m_s.defaults.folder = before.folder;
    m_s.defaults.keepNewest = 0;   // deleting old videos is never a starting option
    saveSettingsSoon();
    const QString said = QStringLiteral("New channels start with %1's options from now on.").arg(c->name);
    log(said);
    tell(said, QStringLiteral("ok"), QStringLiteral("Undo"), [this, before] {
        m_s.defaults = before;
        saveSettingsSoon();
        const QString undone = QStringLiteral("New channels start with the options they had before.");
        log(undone);
        tell(undone, QStringLiteral("ok"));
    });
}

void YouTubePage::channelOptionsChanged()
{
    if (m_loadingOptions) return;
    Channel* c = current();
    if (!c) return;
    const QString oldQuality = c->options.quality;
    c->options.folder = QDir::fromNativeSeparators(m_csFolder->text().trimmed());
    if (const QString own = QDir::toNativeSeparators(c->options.folder); own != m_csFolder->text() && !m_csFolder->hasFocus()) {
        const QSignalBlocker quiet(m_csFolder);
        m_csFolder->setText(own);
    }
    c->options.quality = m_csQuality->currentData().toString();
    c->options.format = m_csFormat->currentData().toString();
    c->options.naming = m_csNaming->currentData().toString();
    c->options.subtitles = m_csSubs->currentData().toString();
    c->options.sponsors = m_csSponsors->currentData().toString();
    if (c->options.quality != oldQuality) {
        // The size estimates follow the quality (videos already downloaded keep theirs).
        for (Video& v : c->videos)
            if (v.status != Status::Done) v.bytes = core::estimateBytes(v.seconds, c->options.quality);
        m_model->refresh();
        refreshChannelList();
    }
    updateSummary();
    updateButtons();
    saveChannelsSoon();
}

void YouTubePage::addChannel()
{
    if (!m_lookingUp.isEmpty()) return;
    const QString pasted = m_urlEdit->text().trimmed();
    auto showNote = [this](const QString& text, const QString& tone) {
        m_addNote->setText(text);
        m_addNote->setProperty("tone", tone);
        m_addNote->setObjectName(tone.isEmpty() ? QStringLiteral("muted") : QString());
        m_addNote->style()->unpolish(m_addNote);
        m_addNote->style()->polish(m_addNote);
        m_addNote->show();
        QTimer::singleShot(10000, m_addNote, [this, text] {     // with nothing in the field there is nothing left to say
            if (m_urlEdit->text().trimmed().isEmpty() && m_addNote->text() == text) m_addNote->hide();
        });
    };
    if (pasted.isEmpty()) {
        showNote(QStringLiteral("Paste a channel's link first, such as youtube.com/@name."), QStringLiteral("err"));
        fixes::focus(m_urlEdit);
        return;
    }
    const QString url = core::channelUrl(pasted);
    if (url.isEmpty()) {
        showNote(QStringLiteral("This isn't a channel's link. Open the channel on YouTube and copy the address from "
                                "there; it looks like youtube.com/@name."),
                 QStringLiteral("err"));
        fixes::focus(m_urlEdit);
        return;
    }
    for (int i = 0; i < m_channels.size(); ++i) {
        if (m_channels.at(i)->url.compare(url, Qt::CaseInsensitive) == 0) {
            selectChannel(i);
            showNote(QStringLiteral("%1 is already in the list.").arg(m_channels.at(i)->name), QString());
            return;
        }
    }
    m_lookingUp = url;
    m_addBtn->setEnabled(false);
    m_addBtn->setText(QStringLiteral("Looking Up…"));
    showNote(QStringLiteral("Looking up %1 and listing its videos…").arg(core::channelLabel(url)), QString());
    log(QStringLiteral("Looking up %1…").arg(url));
    withTools([this, url] { m_engine->lookUp(url); });
}

void YouTubePage::onLookedUp(const QString& url, const core::Channel& found)
{
    if (url != m_lookingUp) return;
    m_lookingUp.clear();
    m_addBtn->setEnabled(true);
    m_addBtn->setText(QStringLiteral("Add"));
    m_addNote->hide();
    m_urlEdit->clear();
    for (int i = 0; i < m_channels.size(); ++i) {   // the same channel under another address
        if (m_channels.at(i)->id == found.id) {
            selectChannel(i);
            log(QStringLiteral("%1 is already in the list.").arg(found.name));
            tell(QStringLiteral("%1 is already in the list.").arg(found.name));
            return;
        }
    }
    auto c = std::make_shared<Channel>(found);
    c->options = m_s.defaults;
    c->options.keepNewest = 0;   // (whatever a settings file says: deleting is chosen for one channel, and asked)
    c->lastChecked = QDateTime::currentDateTime();
    int limit = int(c->videos.size());
    if (m_s.startWith == QLatin1String("newest10")) limit = 10;
    else if (m_s.startWith == QLatin1String("newest50")) limit = 50;
    else if (m_s.startWith == QLatin1String("none")) limit = 0;
    int chosen = 0;
    for (Video& v : c->videos) {
        v.bytes = core::estimateBytes(v.seconds, c->options.quality);
        v.chosen = chosen < limit && c->options.newKinds.contains(core::kindKey(v.kind));
        chosen += v.chosen;
    }
    const int existing = m_engine->isSample() ? 0 : core::findExisting(*c);   // added again: its videos are found
    if (existing > 0)
        log(QStringLiteral("%1: %2 already in the library folder.")
                .arg(c->name, core::fmt::countOf(existing, QStringLiteral("video"), QStringLiteral("videos"))));
    m_channels << c;
    refreshChannelList();
    m_search->clear();                                        // (what was looked for in another channel's titles)
    selectChannel(int(m_channels.size()) - 1);
    updateButtons();
    updateProgress();
    saveChannelsSoon();
    QStringList kinds;                                        // counted by kind, as the list under it does
    for (const auto& [kind, one, many] : {std::tuple{core::Kind::Video, "video", "videos"},
                                          std::tuple{core::Kind::Short, "Short", "Shorts"},
                                          std::tuple{core::Kind::Stream, "live stream", "live streams"}}) {
        const auto n = std::count_if(c->videos.cbegin(), c->videos.cend(), [kind = kind](const Video& v) { return v.kind == kind; });
        if (n > 0) kinds << core::fmt::countOf(n, QString::fromLatin1(one), QString::fromLatin1(many));
    }
    const QString added = kinds.isEmpty() ? QStringLiteral("Added %1. It has no videos yet.").arg(c->name)
                                          : QStringLiteral("Added %1: %2. %3 chosen.").arg(c->name, listed(kinds), chosen > 0 ? core::fmt::count(chosen) : QStringLiteral("None"));
    log(added);
    tell(added, QStringLiteral("ok"));
    fetchMissingDetails(*c);
}

void YouTubePage::onLookUpFailed(const QString& url, const QString& reason)
{
    if (url != m_lookingUp) return;
    m_lookingUp.clear();
    m_addBtn->setEnabled(true);
    m_addBtn->setText(QStringLiteral("Add"));
    m_addNote->setText(reason);
    m_addNote->setProperty("tone", QStringLiteral("err"));
    m_addNote->setObjectName(QString());
    m_addNote->style()->unpolish(m_addNote);
    m_addNote->style()->polish(m_addNote);
    m_addNote->show();
    logBad(QStringLiteral("Couldn't add %1: %2").arg(url, reason));
}

void YouTubePage::checkChannels(const QList<int>& indexes)
{
    int started = 0;
    QList<Channel> toCheck;
    for (int i : indexes) {
        if (i < 0 || i >= m_channels.size()) continue;
        const Channel& c = *m_channels.at(i);
        if (m_checking.contains(c.id)) continue;
        m_checking.insert(c.id);
        toCheck << c;
        ++started;
    }
    if (!started) {
        m_checkByHand = false;
        return;
    }
    if (m_checking.size() == started) {   // a new round
        m_checked = m_checkAdded = 0;
        m_checkFailed.clear();
    }
    withTools([this, toCheck] {
        for (const Channel& c : toCheck)
            if (m_checking.contains(c.id)) m_engine->check(c);
    });
    log(QStringLiteral("Checking %1 for new videos…")
            .arg(started == 1 ? m_channels.at(indexes.first())->name : core::fmt::countOf(started, QStringLiteral("channel"), QStringLiteral("channels"))));
    refreshChannelList();
    updateButtons();
}

void YouTubePage::onChecked(const QString& channelId, const core::Channel& fresh)
{
    m_checking.remove(channelId);
    Channel* c = channelById(channelId);
    if (c) {
        const bool shown = c == current();
        if (!fresh.name.isEmpty()) c->name = fresh.name;
        if (!fresh.description.isEmpty()) c->description = fresh.description;
        if (!fresh.avatarUrl.isEmpty()) c->avatarUrl = fresh.avatarUrl;
        if (!fresh.bannerUrl.isEmpty()) c->bannerUrl = fresh.bannerUrl;
        const QStringList since = c->newVideos == core::NewVideos::Download ? core::sinceLastCheck(*c, fresh.videos) : QStringList();
        const core::MergeResult r = core::mergeUploads(*c, fresh.videos, true);
        for (const QString& id : since)
            if (const Video* v = c->find(id); v && c->wants(*v) && !c->toLoad.contains(id)) c->toLoad << id;
        c->lastFound = r.added;
        m_checkAgain.remove(channelId);
        ++m_checked;
        m_checkAdded += r.added;
        const int found = m_engine->isSample() ? 0 : core::findExisting(*c);
        c->lastChecked = m_clock ? m_clock() : QDateTime::currentDateTime();
        if (shown) {
            m_model->refresh();
            updateSummary();
        }
        if (r.added == 0) log(QStringLiteral("%1: no new videos.").arg(c->name));
        else log(QStringLiteral("%1: %2, %3 chosen for download.")
                     .arg(c->name, core::fmt::countOf(r.added, QStringLiteral("new video"), QStringLiteral("new videos")), core::fmt::count(r.chosen)));
        if (found > 0)
            log(QStringLiteral("%1: %2 already in the library folder.").arg(c->name, core::fmt::countOf(found, QStringLiteral("video"), QStringLiteral("videos"))));
        if (const int gone = core::findMissing(*c); gone > 0) {
            if (shown) m_model->refresh();
            log(QStringLiteral("%1: %2 no longer in the library folder: marked Deleted and left out (tick one to download it again).")
                    .arg(c->name, core::fmt::countOf(gone, QStringLiteral("video is"), QStringLiteral("videos are"))));
        }
        saveChannelsSoon();
        fetchMissingDetails(*c);   // new Shorts' lengths and dates
    }
    refreshChannelList();
    updateButtons();
    updateProgress();
    checkEnded();
}

void YouTubePage::onCheckFailed(const QString& channelId, const QString& reason)
{
    m_checking.remove(channelId);
    const Channel* c = channelById(channelId);
    m_checkFailed << (c ? c->name : channelId);
    m_checkAgain.insert(channelId, (m_clock ? m_clock() : QDateTime::currentDateTime()).addSecs(1800));
    logBad(QStringLiteral("Couldn't check %1: %2").arg(m_checkFailed.last(), reason));
    refreshChannelList();
    updateButtons();
    checkEnded();
}

// Every channel has answered: what came of it is told where it was asked for.
void YouTubePage::checkEnded()
{
    if (!m_checking.isEmpty()) return;
    if (std::exchange(m_checkByHand, false) && !m_headless) {
        const QString found = m_checkAdded > 0 ? core::fmt::countOf(m_checkAdded, QStringLiteral("new video"), QStringLiteral("new videos")) : QStringLiteral("No new videos");
        const QString where = m_checked == 1 ? QString() : QStringLiteral(" in %1").arg(core::fmt::countOf(m_checked, QStringLiteral("channel"), QStringLiteral("channels")));
        if (m_checkFailed.isEmpty()) tell(found + where + QLatin1Char('.'), QStringLiteral("ok"));
        else if (m_checked == 0) tell(QStringLiteral("Couldn't check %1. Activity says why.").arg(listed(m_checkFailed)), QStringLiteral("err"));
        else tell(QStringLiteral("%1%2. Couldn't check %3: Activity says why.").arg(found, where, listed(m_checkFailed)), QStringLiteral("warn"));
    }
    if (std::exchange(m_startAfterCheck, false)) {
        // What is ticked, as ever; but not of a channel whose new videos are only to be ticked.
        const bool some = !m_headless && std::any_of(m_channels.cbegin(), m_channels.cend(), [](const auto& c) { return c->newVideos == core::NewVideos::Tick; });
        if (!some) startDownload();
        else {
            QSet<QString> ids;
            for (const auto& c : std::as_const(m_channels))
                if (c->newVideos != core::NewVideos::Tick)
                    for (const Video& v : std::as_const(c->videos))
                        if (c->wants(v)) ids << v.id;
            m_again.clear();
            m_sameJob = false;
            if (!ids.isEmpty()) startOnly(ids);
        }
    }
    loadNew();
}

// ---------------------------------------------------------------------------------------------------------------
// Automatic Checks of Channels

void YouTubePage::checkAsInSettings()
{
    QList<int> all;                        // (those with a time of their own, or By Hand, aren't meant)
    for (int i = 0; i < m_channels.size(); ++i)
        if (m_channels.at(i)->checkPlan.isEmpty()) all << i;
    if (all.isEmpty()) return;
    log(QStringLiteral("Checking %1 for new videos (every %2).")
            .arg(all.size() == m_channels.size() ? QStringLiteral("every channel") : core::fmt::countOf(all.size(), QStringLiteral("channel"), QStringLiteral("channels")),
                 core::fmt::countOf(m_s.autoCheckHours, QStringLiteral("hour"), QStringLiteral("hours"))));
    m_startAfterCheck = m_queue->state() == core::DownloadQueue::State::Idle;
    checkChannels(all);
}

void YouTubePage::checkWhatIsDue()
{
    if (m_headless) return;
    const QDateTime now = m_clock ? m_clock() : QDateTime::currentDateTime();
    QList<int> due;
    QStringList names;
    for (int i = 0; i < m_channels.size(); ++i) {
        const Channel& c = *m_channels.at(i);
        if (c.checkPlan.isEmpty() || m_checking.contains(c.id) || m_checkAgain.value(c.id, now) > now) continue;
        if (!core::times::isDue(core::times::Plan::of(c.checkPlan), c.lastChecked, c.checkSince, now)) continue;
        due << i;
        names << c.name;
    }
    if (!due.isEmpty()) {
        log(QStringLiteral("Time for an automatic check: %1.").arg(names.size() > 5 ? core::fmt::countOf(names.size(), QStringLiteral("channel"), QStringLiteral("channels")) : listed(names)));
        checkChannels(due);
    } else if (m_checking.isEmpty()) {
        loadNew();                         // (what the last run of the app found and didn't finish)
    }
}

bool YouTubePage::loadNew()
{
    if (m_headless || m_preparing || m_queue->state() != core::DownloadQueue::State::Idle) return false;   // (again when that is done)
    QSet<QString> ids;
    bool other = false;
    for (const auto& c : std::as_const(m_channels)) {
        if (c->toLoad.isEmpty()) continue;
        // Unticked meanwhile, left out by Include, downloaded, or it failed: not any more.
        other |= c->toLoad.removeIf([&](const QString& id) {
            const Video* v = c->find(id);
            return !v || !c->wants(*v) || v->status == Status::Failed;
        }) > 0;
        if (canSaveTo(*c)) ids.unite(QSet<QString>(c->toLoad.cbegin(), c->toLoad.cend()));
    }
    if (other) saveChannelsSoon();
    if (ids.isEmpty()) return false;
    m_again.clear();
    m_sameJob = false;
    startOnly(ids);
    return true;
}

void YouTubePage::openChecks()
{
    if (m_channels.isEmpty()) return;
    const QDateTime now = m_clock ? m_clock() : QDateTime::currentDateTime();
    QPointer<ChannelChecksDialog> d = new ChannelChecksDialog(channels(), m_s, now, window());
    const bool save = d->exec() == QDialog::Accepted;
    if (!d) return;
    const QList<ChannelChecksDialog::Row> rows = d->rows();
    d->deleteLater();
    if (!save) return;
    int changed = 0;
    for (const ChannelChecksDialog::Row& r : rows) {
        Channel* c = channelById(r.id);
        if (!c) continue;                  // (removed meanwhile)
        const QString plan = r.plan.text();
        // With a time of its own the window says Only Tick, so that is what counts: also when Settings' check of the others downloads what is ticked.
        const core::NewVideos news = !plan.isEmpty() && r.news == core::NewVideos::AsBefore ? core::NewVideos::Tick : r.news;
        if (plan == c->checkPlan && news == c->newVideos) continue;
        ++changed;
        if (plan != c->checkPlan) {
            c->checkPlan = plan;
            c->checkSince = plan.isEmpty() ? QDateTime() : now;
            m_checkAgain.remove(c->id);
        }
        if (news != core::NewVideos::Download) c->toLoad.clear();
        c->newVideos = news;
        const QString then = news == core::NewVideos::Download ? QStringLiteral(" What it finds is downloaded.") : news == core::NewVideos::Tick ? QStringLiteral(" What it finds is only ticked.") : QString();
        log(QStringLiteral("Automatic check of %1: %2.").arg(c->name, core::times::label(r.plan)) + then);
    }
    if (changed == 0) return;
    saveChannelsSoon();
    tell(QStringLiteral("Saved for %1.").arg(changed == 1 ? QStringLiteral("one channel") : QStringLiteral("%1 channels").arg(changed)), QStringLiteral("ok"));
}

// ---------------------------------------------------------------------------------------------------------------
// Shorts' lengths and dates (the listing has neither)

void YouTubePage::fetchMissingDetails(const Channel& c)
{
    if (m_engine->isSample()) return;
    if (auto* yt = qobject_cast<core::YtDlpEngine*>(m_engine); yt && yt->fetchingDetails(c.id)) return;   // already on it
    QStringList ids;
    for (const Video& v : c.videos)
        if ((v.seconds <= 0 || !v.uploaded.isValid()) && v.status != Status::Unavailable) ids << v.id;
    if (ids.isEmpty()) return;
    // About 2.5 s a video, three at a time.
    const int seconds = qMax(10, int(ids.size()) * 5 / 6);
    log(QStringLiteral("%1: looking up the lengths and dates of %2, which YouTube lists without them (%3).")
            .arg(c.name, core::fmt::countOf(ids.size(), QStringLiteral("video"), QStringLiteral("videos")), core::fmt::timeLeft(seconds)));
    const QString id = c.id;
    withTools([this, id, ids] { m_engine->fetchDetails(id, ids); });
}

void YouTubePage::onDetailsFound(const QString& channelId, const QString& videoId, int seconds, const QDate& uploaded)
{
    m_pendingDetails[channelId].insert(videoId, {seconds, uploaded});
    if (!m_detailsTimer.isActive()) m_detailsTimer.start();
}

void YouTubePage::applyDetails()
{
    if (m_pendingDetails.isEmpty()) return;
    bool shown = false;
    for (auto ch = m_pendingDetails.cbegin(); ch != m_pendingDetails.cend(); ++ch) {
        Channel* c = channelById(ch.key());
        if (!c) continue;
        for (auto it = ch.value().cbegin(); it != ch.value().cend(); ++it) {
            Video* v = c->find(it.key());
            if (!v) continue;
            if (it.value().first > 0) v->seconds = it.value().first;
            if (it.value().second.isValid()) v->uploaded = it.value().second;
            if (v->status != Status::Done) v->bytes = core::estimateBytes(v->seconds, c->options.quality);
        }
        // Newest first again, now that the Shorts have their dates (episode numbers count on that order).
        std::stable_sort(c->videos.begin(), c->videos.end(), [](const Video& a, const Video& b) { return a.uploaded > b.uploaded; });
        shown = shown || c == current();
    }
    m_pendingDetails.clear();
    if (shown) {
        m_model->refresh();
        updateSummary();
    }
    refreshChannelList();
    updateProgress();
    saveChannelsSoon();
}

// ---------------------------------------------------------------------------------------------------------------
// The library folder as it is now: files deleted or put there outside the app

void YouTubePage::refreshFromDisk(const QStringList& ids, bool manual)
{
    if (m_engine->isSample()) {
        if (manual) tell(QStringLiteral("Sample channels have no files, so there is nothing to look at on the disk."));
        return;
    }
    if (m_diskBusy) {                   // one look at a time: this one follows
        if (ids.isEmpty()) m_diskAgain = {QStringLiteral("*")};
        else if (!m_diskAgain.contains(QStringLiteral("*")))
            for (const QString& id : ids)
                if (!m_diskAgain.contains(id)) m_diskAgain << id;
        m_diskAgainManual = m_diskAgainManual || manual;
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<Channel> copies;
    for (const auto& c : std::as_const(m_channels)) {
        if (!ids.isEmpty() && !ids.contains(c->id)) continue;
        if (!manual && now - m_diskLast.value(c->id, 0) < 3000) continue;   // looked at a moment ago
        m_diskLast.insert(c->id, now);
        copies << *c;
    }
    if (copies.isEmpty()) return;
    m_diskBusy = true;
    updateButtons();
    // On a worker thread: a big library on a slow disk (or a network share) mustn't freeze the window.
    auto scanned = std::make_shared<QList<Channel>>(copies);
    QThread* t = QThread::create([scanned] {
        for (Channel& c : *scanned) {
            core::findExisting(c);
            core::findMissing(c);
        }
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    connect(t, &QThread::finished, this, [this, scanned, manual] {
        m_diskBusy = false;
        applyDiskResults(*scanned, manual);
        if (!m_diskAgain.isEmpty()) {
            const QStringList again = m_diskAgain.contains(QStringLiteral("*")) ? QStringList() : m_diskAgain;
            const bool againManual = m_diskAgainManual;
            m_diskAgain.clear();
            m_diskAgainManual = false;
            refreshFromDisk(again, againManual);
        }
    });
    t->start();
}

void YouTubePage::applyDiskResults(const QList<Channel>& scanned, bool manual)
{
    int foundAll = 0, goneAll = 0;
    for (const Channel& s : scanned) {
        Channel* c = channelById(s.id);
        if (!c) continue;   // removed meanwhile
        int found = 0, gone = 0;
        for (const Video& sv : s.videos) {
            Video* v = c->find(sv.id);
            if (!v || v->status == Status::Waiting || v->status == Status::Downloading) continue;   // a download decides those
            const bool foundNow = sv.status == Status::Done && v->status != Status::Done;
            const bool goneNow = sv.status == Status::Deleted && v->status == Status::Done;
            const bool moved = sv.status == Status::Done && v->status == Status::Done && sv.file != v->file;
            if (!foundNow && !goneNow && !moved) continue;
            v->status = sv.status;
            v->file = sv.file;
            v->chosen = sv.chosen;
            v->byHand = sv.byHand;
            v->note = sv.note;
            if (sv.status == Status::Done && sv.bytes > 0) v->bytes = sv.bytes;
            found += foundNow;
            gone += goneNow;
        }
        if (found > 0)
            log(QStringLiteral("%1: %2 found in the library folder.").arg(c->name, core::fmt::countOf(found, QStringLiteral("video"), QStringLiteral("videos"))));
        if (gone > 0)
            log(QStringLiteral("%1: %2 no longer in the library folder: marked Deleted and left out (tick one to download it again).")
                    .arg(c->name, core::fmt::countOf(gone, QStringLiteral("video is"), QStringLiteral("videos are"))));
        foundAll += found;
        goneAll += gone;
    }
    if (foundAll > 0 || goneAll > 0) {
        m_model->refresh();
        refreshChannelList();
        updateSummary();
        updateProgress();
        saveChannelsSoon();
    } else if (manual) {
        log(QStringLiteral("Refresh From Disk: the library folder holds what the list says."));
    }
    if (manual) {
        QStringList parts;
        if (foundAll > 0) parts << QStringLiteral("%1 found").arg(few(foundAll));
        if (goneAll > 0) parts << QStringLiteral("%1 no longer there").arg(few(goneAll));
        tell(parts.isEmpty() ? QStringLiteral("Looked in the folders of %1: nothing has changed.").arg(core::fmt::countOf(scanned.size(), QStringLiteral("channel"), QStringLiteral("channels")))
                             : QStringLiteral("Looked in the library folder: %1.").arg(parts.join(QStringLiteral(", "))),
             QStringLiteral("ok"));
    }
    updateButtons();
    emit diskRefreshed();
}

void YouTubePage::removeChannel(int index)
{
    if (index < 0 || index >= m_channels.size()) return;
    if (m_queue->state() != core::DownloadQueue::State::Idle) return;
    const QString name = m_channels.at(index)->name;
    if (!asks::sure(this, {QStringLiteral("Remove %1 from the list?").arg(name),
                           QStringLiteral("Its downloaded videos stay in the library folder. Adding the channel again later finds them."),
                           QStringLiteral("Remove"), false, QStringLiteral("Remove Channel")})) return;
    const std::shared_ptr<Channel> removed = m_channels.at(index);
    m_channels.removeAt(index);
    refreshChannelList();
    selectChannel(m_channels.isEmpty() ? -1 : qMin(index, int(m_channels.size()) - 1));
    updateButtons();
    updateProgress();
    saveChannelsSoon();
    log(QStringLiteral("Removed %1 from the list. Its files stay in the library folder.").arg(name));
    tell(QStringLiteral("Removed %1. Its files stay in the library folder.").arg(name), QStringLiteral("ok"), QStringLiteral("Undo"), [this, removed, index] {
        if (channelById(removed->id)) return;   // added again meanwhile
        const int at = qMin(index, int(m_channels.size()));
        m_channels.insert(at, removed);
        refreshChannelList();
        selectChannel(at);
        updateButtons();
        saveChannelsSoon();
        log(QStringLiteral("%1 is back in the list.").arg(removed->name));
    });
}

void YouTubePage::moveChannel(int index, int by)
{
    const int to = index + by;
    if (index < 0 || to < 0 || to >= m_channels.size()) return;
    m_channels.move(index, to);
    refreshChannelList();
    selectChannel(to);
    saveChannelsSoon();
}

void YouTubePage::channelMenu(const QPoint& pos)
{
    QListWidgetItem* it = m_channelList->itemAt(pos);
    if (!it) return;
    m_channelList->setCurrentItem(it);
    const int i = m_channelList->row(it);
    const Channel* c = current();
    if (!c) return;
    QMenu m(this);
    m.setToolTipsVisible(true);
    QAction* check = m.addAction(QStringLiteral("Check for New Videos"), this, [this, i] {
        m_checkByHand = true;
        checkChannels({i});
    });
    menus::setAvailable(check, !m_checking.contains(c->id), QStringLiteral("This channel is being checked."));
    m.addAction(QStringLiteral("Automatic Checks of Channels…"), this, &YouTubePage::openChecks);
    m.addSeparator();
    const QString why = whyNoFolder(c);
    QAction* folder = m.addAction(QStringLiteral("Open Channel Folder"), this, [this, c] {
        openFolder(QDir(c->options.folder).filePath(core::naming::safeName(c->name, 80)));
    });
    menus::setAvailable(folder, why.isEmpty(), why);
    m.addAction(QStringLiteral("Open Channel on YouTube"), this, [c] { QDesktopServices::openUrl(QUrl(c->url)); });
    m.addAction(QStringLiteral("Copy Channel Link"), this, [this, c] {
        QGuiApplication::clipboard()->setText(c->url);
        tell(QStringLiteral("Copied %1's link.").arg(c->name), QStringLiteral("ok"));
    });
    m.addSeparator();
    menus::setAvailable(m.addAction(QStringLiteral("Move Up"), this, [this, i] { moveChannel(i, -1); }), i > 0,
                        QStringLiteral("Already at the top of the list."));
    menus::setAvailable(m.addAction(QStringLiteral("Move Down"), this, [this, i] { moveChannel(i, 1); }), i < m_channels.size() - 1,
                        QStringLiteral("Already at the bottom of the list."));
    m.addSeparator();
    // The Tools menu's own command (its Delete key shown, and changeable with a right-click).
    m.addAction(m_removeAct);
    menus::setAvailable(m_removeAct, m_queue->state() == core::DownloadQueue::State::Idle, QStringLiteral("Stop the download first."));
    menus::giveIcons(&m);
    m.exec(m_channelList->viewport()->mapToGlobal(pos));
    menus::setAvailable(m_removeAct, true, QString());
}

void YouTubePage::openFolder(const QString& folder)
{
    if (folder.isEmpty()) {
        tell(QStringLiteral("No library folder is chosen yet: choose one in Channel Settings or in Settings, YouTube, Folder on This PC."), QStringLiteral("warn"));
        return;
    }
    if (!QFileInfo(folder).isDir()) {
        if (m_engine->isSample()) {
            tell(QStringLiteral("%1 doesn't exist: the sample channels make no folders.").arg(QDir::toNativeSeparators(folder)));
            return;
        }
        if (!asks::sure(this, {QStringLiteral("Make this folder?"), QStringLiteral("%1 doesn't exist yet.").arg(QDir::toNativeSeparators(folder)), QStringLiteral("Make Folder")})) return;
        if (!QDir().mkpath(folder)) {
            fail(QStringLiteral("Couldn't make the folder %1.").arg(QDir::toNativeSeparators(folder)));
            return;
        }
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

// ---------------------------------------------------------------------------------------------------------------
// Videos

QList<int> YouTubePage::selectedSourceRows() const
{
    QList<int> rows;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) rows << m_filter->mapToSource(i).row();
    std::sort(rows.begin(), rows.end());
    return rows;
}

void YouTubePage::setChosen(const QList<int>& rows, bool on)
{
    m_model->choose(rows, on);
}

void YouTubePage::openVideo(const QModelIndex& row)
{
    if (const Video* v = m_model->videoAt(m_filter->mapToSource(row).row()))
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.youtube.com/watch?v=") + v->id));
}

// Starts at once, for these videos only. A file that is still there is replaced, which is asked first.
void YouTubePage::downloadAgain(const QList<int>& rows)
{
    Channel* c = current();
    if (!c || m_queue->state() != core::DownloadQueue::State::Idle || m_preparing) return;
    QSet<QString> ids, there;
    QString title;
    for (const int r : rows) {
        const Video& v = c->videos.at(r);
        if (v.status != Status::Done && v.status != Status::Failed) continue;
        ids << v.id;
        title = v.title;
        if (v.status == Status::Done && !m_engine->isSample() && !v.file.isEmpty() && QFileInfo::exists(v.file)) there << v.id;
    }
    if (ids.isEmpty()) return;
    if (!canSaveTo(*c)) checkFolder();   // the drive may be there again
    if (!canSaveTo(*c)) {   // said before anything changes: the video stays Downloaded
        fail(QStringLiteral("Nothing is downloaded: the Save To folder can't be used. Choose one in Channel Settings."));
        return;
    }
    if (!there.isEmpty()
        && !asks::sure(this, {ids.size() == 1 ? QStringLiteral("Download “%1” again?").arg(title) : QStringLiteral("Download these %1 again?").arg(few(ids.size())),
                              there.size() == 1 ? QStringLiteral("Its file in the library folder is replaced once the new one is complete. If the download fails, the file stays.")
                                                : QStringLiteral("%1 files in the library folder are replaced, each once its new one is complete. If a download fails, its file stays.").arg(core::fmt::count(there.size())),
                              QStringLiteral("Download Again")})) return;
    for (const int r : rows) {
        Video& v = c->videos[r];
        if (!ids.contains(v.id)) continue;
        v.status = Status::None;
        v.note.clear();
        v.chosen = true;
    }
    m_model->refresh();
    updateSummary();
    refreshChannelList();
    saveChannelsSoon();
    m_again = there;
    startOnly(ids);
}

void YouTubePage::chooseVisible(bool on)
{
    Channel* c = current();
    if (!c) return;
    QList<int> rows;
    QHash<QString, Video> before;   // for Undo: twenty ticks set by hand are quickly lost with one click
    for (int r = 0; r < m_filter->rowCount(); ++r) {
        rows << m_filter->mapToSource(m_filter->index(r, 0)).row();
        const Video& v = c->videos.at(rows.last());
        if (v.chosen != on && !(on && v.status == Status::Unavailable)) before.insert(v.id, v);
    }
    setChosen(rows, on);
    if (before.isEmpty()) return;
    const QString n = core::fmt::countOf(before.size(), on ? QStringLiteral("more video is") : QStringLiteral("video is"), on ? QStringLiteral("more videos are") : QStringLiteral("videos are"));
    tell(on ? QStringLiteral("%1 chosen.").arg(n) : QStringLiteral("%1 no longer chosen.").arg(n), QStringLiteral("ok"),
         QStringLiteral("Undo"), [this, id = c->id, before, on] {
             Channel* was = channelById(id);
             if (!was) return;
             for (Video& v : was->videos) {
                 const auto b = before.constFind(v.id);
                 if (b == before.cend() || v.chosen != on) continue;   // (changed since: left alone)
                 v.chosen = b->chosen;
                 v.byHand = b->byHand;
                 if (v.status == Status::None && b->status != Status::Done) {   // ticking takes "Failed" away
                     v.status = b->status;
                     v.note = b->note;
                 }
             }
             m_model->refresh();
             refreshChannelList();
             updateSummary();
             updateProgress();
             saveChannelsSoon();
         });
}

void YouTubePage::toggleSelected()
{
    const QList<int> rows = selectedSourceRows();
    if (rows.isEmpty()) return;
    bool allOn = true;
    for (int r : rows)
        if (const Video* v = m_model->videoAt(r)) allOn = allOn && v->chosen;
    setChosen(rows, !allOn);
}

void YouTubePage::videoMenu(const QPoint& pos)
{
    const QModelIndex at = m_table->indexAt(pos);
    if (at.isValid() && !m_table->selectionModel()->isRowSelected(at.row(), {}))
        m_table->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const QList<int> rows = selectedSourceRows();
    if (rows.isEmpty()) return;
    Channel* c = current();
    if (!c) return;
    showPreview(-1);
    int chosen = 0, done = 0, failed = 0, clearable = 0;
    for (int r : rows) {
        const Video* v = m_model->videoAt(r);
        chosen += v->chosen;
        done += v->status == Status::Done;
        failed += v->status == Status::Failed;
        clearable += v->status == Status::Failed || v->status == Status::Unavailable || v->status == Status::Deleted;
    }
    const bool idle = m_queue->state() == core::DownloadQueue::State::Idle;
    QMenu m(this);
    m.setToolTipsVisible(true);
    QAction* choose = m.addAction(QStringLiteral("Choose"), this, [this, rows] { setChosen(rows, true); });
    choose->setShortcut(QKeySequence(Qt::Key_Space));
    menus::setAvailable(choose, chosen < rows.size(), rows.size() == 1 ? QStringLiteral("Already chosen.") : QStringLiteral("All already chosen."));
    menus::setAvailable(m.addAction(QStringLiteral("Leave Out"), this, [this, rows] { setChosen(rows, false); }), chosen > 0,
                        rows.size() == 1 ? QStringLiteral("Not chosen.") : QStringLiteral("None of them is chosen."));
    m.addSeparator();
    QAction* again = m.addAction(done == 0 && failed > 0 ? QStringLiteral("Try Again") : QStringLiteral("Download Again"), this, [this, rows] { downloadAgain(rows); });
    menus::setAvailable(again, (done + failed) > 0 && idle,
                        !idle ? QStringLiteral("Stop the download first.") : QStringLiteral("Only downloaded or failed videos can be downloaded again."));
    m.addAction(m_clearStatusAct);
    menus::setAvailable(m_clearStatusAct, clearable > 0, QStringLiteral("Only Failed, Unavailable and Deleted can be cleared."));
    m.addSeparator();
    const Video* first = m_model->videoAt(rows.first());
    const QString link = QStringLiteral("https://www.youtube.com/watch?v=") + first->id;
    m.addAction(QStringLiteral("Open on YouTube"), this, [link] { QDesktopServices::openUrl(QUrl(link)); });
    // The Tools menu's Copy Video Links (Ctrl+C here), named for what's selected.
    m_copyLinksAct->setText(rows.size() == 1 ? QStringLiteral("Copy Link") : QStringLiteral("Copy Links"));
    menus::setAvailable(m_copyLinksAct, true, QString());
    m.addAction(m_copyLinksAct);
    QAction* show = m.addAction(QStringLiteral("Show in Folder"), this, [this, first] {
        const QString f = first->file;
        openFolder(f.isEmpty() ? QString() : QFileInfo(f).absolutePath());
    });
    menus::setAvailable(show, first->status == Status::Done && !first->file.isEmpty(), QStringLiteral("Not downloaded yet."));
    menus::giveIcons(&m);
    m.exec(m_table->viewport()->mapToGlobal(pos));
    m_copyLinksAct->setText(QStringLiteral("&Copy Video Links"));
}

// In a strip of its own at the list's right edge the preview comes at once. With no room for that (a small window) it comes over
// the page, beside the pointer, once that rests on a title: whole, and not in the way while the pointer passes by.
void YouTubePage::showPreview(int proxyRow)
{
    m_previewTimer.stop();
    if (!m_s.showThumbnails || proxyRow < 0 || proxyRow >= m_filter->rowCount() || m_table->selecting()) {
        m_preview->hide();
        return;
    }
    if (!previewFloats()) {
        placePreview(proxyRow);
        return;
    }
    m_preview->hide();
    m_previewTimer.start();
}

bool YouTubePage::previewFloats() const { return m_table->rightReserve() <= 0; }

void YouTubePage::placePreview(int proxyRow)
{
    const Video* v = proxyRow < 0 || proxyRow >= m_filter->rowCount() || m_table->selecting()
                         ? nullptr : m_model->videoAt(m_filter->mapToSource(m_filter->index(proxyRow, 0)).row());
    if (!v) {
        m_preview->hide();
        return;
    }
    QWidget* vp = m_table->viewport();
    const bool floats = previewFloats();
    QWidget* in = floats ? static_cast<QWidget*>(this) : vp;
    if (m_preview->parentWidget() != in) m_preview->setParent(in);
    m_preview->showVideo(*v, v->bytes > 0 ? core::fmt::size(v->bytes, m_s.dataUnit) : QString());
    if (!m_engine->isSample()) {
        const QImage img = m_net->thumbnail(v->id);   // the real thumbnail; until it arrives, the stand-in
        if (!img.isNull()) m_preview->setImage(img);
    }
    const int rowTop = m_table->rowViewportPosition(proxyRow), rowBottom = rowTop + m_table->rowHeight(proxyRow);
    if (floats) {
        const int w = qBound(190, width() * 28 / 100, 260), h = m_preview->heightForWidth(w);
        m_preview->setFixedSize(w, h);
        const int top = vp->mapTo(this, QPoint(0, rowTop)).y(), bottom = vp->mapTo(this, QPoint(0, rowBottom)).y();
        const int x = vp->mapTo(this, m_pointer).x() + 16;
        const int y = bottom + 4 + h <= height() - 8 ? bottom + 4 : top - 4 - h;
        m_preview->move(qBound(8, x, qMax(8, width() - w - 8)), qMax(8, y));
        return;
    }
    const int w = previewWidth();
    const int h = qMin(m_preview->heightForWidth(w), qMax(120, vp->height() - 16));
    m_preview->setFixedSize(w, h);
    int y = rowBottom + 6;
    if (y + h > vp->height() - 8) y = rowTop - h - 6;
    y = qBound(8, y, qMax(8, vp->height() - h - 8));
    // Below (or above) the hovered row, so the row itself and the other rows' columns stay readable.
    m_preview->move(qMax(8, vp->width() - w - 12), y);
}

// The preview's width: about 30 % of the list (160 to 340 px), less in a narrow list, so that it still fits beside
// the other columns and a Title most titles fit in (or the width Title was dragged to).
int YouTubePage::previewWidth() const
{
    const int list = m_table->viewport()->width();
    const int title = m_table->fitsWidth() ? kTitleWidth : m_table->horizontalHeader()->sectionSize(VideoModel::Title);
    return qMax(160, qMin(qBound(160, list * 30 / 100, 340), list - m_table->othersWidth() - title - 24));
}

// While thumbnails are shown, the columns leave a strip free on the list's right for the preview (as Groundhog
// keeps room for its own), so it never covers another row's Size or Status. A list too narrow for both gives the
// titles the room, and the preview then comes over the hovered row's neighbours. Without thumbnails the columns use
// the whole width.
void YouTubePage::applyPreviewRoom()
{
    if (!m_s.showThumbnails) {
        m_table->setRightReserve(nullptr);
        return;
    }
    m_table->setRightReserve([this](int list) {
        const int strip = previewWidth() + 24;
        return list - strip - m_table->othersLeast() >= kTitleLeast ? strip : 0;
    });
}

void YouTubePage::updateSummary()
{
    const Channel* c = current();
    if (!c) {
        m_summary->setParts({m_channels.isEmpty() ? QStringLiteral("No videos yet") : QStringLiteral("No channel chosen")}, {});
        updateEmptyText();
        return;
    }
    // Of the kinds the channel includes, as the channel list counts them; then the kinds Include leaves out, by name.
    QStringList out;
    int included = int(c->videos.size()), done = 0;
    for (const auto& [kind, one, many] : {std::tuple{core::Kind::Video, "video", "videos"},
                                          std::tuple{core::Kind::Short, "Short", "Shorts"},
                                          std::tuple{core::Kind::Stream, "live stream", "live streams"}}) {
        const int n = c->leftOut(kind);
        if (n == 0) continue;
        included -= n;
        out << core::fmt::countOf(n, QString::fromLatin1(one), QString::fromLatin1(many));
    }
    for (const Video& v : c->videos) done += v.status == Status::Done && c->options.includes(v.kind);
    const int shown = m_filter->rowCount(), left = c->toDownload();
    // Where they don't all fit in one line, the least important ones go first.
    QStringList parts;
    QList<int> goFirst;
    const auto add = [&](const QString& text) { parts << text; return int(parts.size()) - 1; };
    const int all = add(few(included));
    const int seen = shown != included ? add(QStringLiteral("%1 shown").arg(core::fmt::count(shown))) : -1;
    const int chosen = add(QStringLiteral("%1 chosen").arg(core::fmt::count(c->chosenCount())));
    add(QStringLiteral("%1 downloaded").arg(core::fmt::count(done)));
    if (left > 0) add(QStringLiteral("%1 to download (about %2)").arg(core::fmt::count(left), core::fmt::size(c->bytesToDownload(), m_s.dataUnit)));
    if (!out.isEmpty()) goFirst << add(QStringLiteral("%1 left out").arg(listed(out)));
    goFirst.prepend(add(agoText(c->lastChecked)));
    goFirst << chosen << all;
    if (seen >= 0) goFirst << seen;
    m_summary->setParts(parts, goFirst);
    const bool any = m_filter->rowCount() > 0;
    for (QPushButton* b : {m_chooseAll, m_chooseNone}) {
        if (b->property("tip").isNull()) b->setProperty("tip", b->toolTip());
        b->setEnabled(any);
        b->setToolTip(any ? b->property("tip").toString() : QStringLiteral("The list shows no videos."));
    }
    updateEmptyText();
}

void YouTubePage::updateEmptyText()
{
    QString text;
    if (m_channels.isEmpty()) text = QStringLiteral("No Channels Added Yet\nPaste a channel's link into Add Channel, and its videos are listed here.");
    else if (!current()) text = QStringLiteral("No Channel Chosen\nClick a channel in the list to see its videos.");
    else if (current()->videos.isEmpty()) text = QStringLiteral("No Videos Found\nCheck for New Videos looks again.");
    else if (m_filter->rowCount() == 0) {
        const Channel* c = current();
        int included = 0;
        for (const Video& v : c->videos) included += c->options.includes(v.kind);
        text = included == 0 ? QStringLiteral("Every Video Is Left Out\nInclude, above the list, chooses which kinds are shown and downloaded.")
                             : QStringLiteral("No Videos Match the Filters\nChange Uploaded or the words in Search Titles.");
    }
    m_emptyText->show(text, !text.isEmpty());
}

void YouTubePage::updateIncludeButton()
{
    // Wide enough for its text plus the menu arrow and the style's padding (its own size hint leaves the arrow out,
    // and the text was cut short: "Include…Streams", 2026-12-20).
    auto fit = [this] { m_includeBtn->setMinimumWidth(QFontMetrics(m_includeBtn->font()).horizontalAdvance(m_includeBtn->text()) + 40); };
    const Channel* c = current();
    m_includeBtn->setEnabled(c != nullptr);
    if (!c) {
        m_includeBtn->setText(QStringLiteral("Include"));
        fit();
        return;
    }
    QStringList on;
    for (QAction* a : std::as_const(m_includeKinds)) {
        const QSignalBlocker b(a);
        a->setChecked(c->options.newKinds.contains(a->data().toString()));
        if (a->isChecked()) on << a->text();
    }
    QString text;
    if (on.size() == m_includeKinds.size()) text = QStringLiteral("Include: Everything");
    else if (on.isEmpty()) text = QStringLiteral("Include: Nothing");
    else text = QStringLiteral("Include: %1").arg(on.join(QStringLiteral(", ")));
    m_includeBtn->setText(text);
    fit();
    m_includeAll->setEnabled(on.size() != m_includeKinds.size());
    m_includeOnlyShorts->setEnabled(c->options.newKinds != QStringList{QStringLiteral("short")});
}

void YouTubePage::setIncluded(const QStringList& kinds)
{
    Channel* c = current();
    if (!c) return;
    QStringList ordered;   // saved in the menu's order, whatever order they were ticked in
    for (const QAction* a : std::as_const(m_includeKinds))
        if (kinds.contains(a->data().toString())) ordered << a->data().toString();
    if (ordered == c->options.newKinds) {
        updateIncludeButton();
        return;
    }
    core::setIncluded(*c, ordered);
    m_filter->setKinds(c->options.newKinds);
    m_model->refresh();
    updateIncludeButton();
    updateSummary();
    refreshChannelList();
    updateButtons();
    saveChannelsSoon();
}

// ---------------------------------------------------------------------------------------------------------------
// Downloads

void YouTubePage::withTools(std::function<void()> then)
{
    if (!m_tools) {
        then();
        return;
    }
    if (m_tools->missing().isEmpty() && !m_tools->busy()) {
        if (auto* yt = qobject_cast<core::YtDlpEngine*>(m_engine)) yt->setTools(m_tools->paths());
        then();
        return;
    }
    m_afterTools << then;
    if (!m_tools->busy()) {
        log(QStringLiteral("Fetching the download tools (%1) into the app data folder. This happens once.")
                .arg(m_tools->missing().join(QStringLiteral(", "))));
        m_tools->ensure();
    }
}

void YouTubePage::applyEngineOptions()
{
    core::EngineOptions o;
    o.writeNfo = m_s.writeNfo;
    o.saveArt = m_s.saveArt;
    o.embedChapters = m_s.embedChapters;
    o.embedSubtitles = m_s.embedSubtitles;
    o.cookiesBrowser = m_s.cookiesBrowser;
    o.limitBytesPerSecond = qint64(m_s.limitMBps) * 1024 * 1024;
    m_engine->setOptions(o);
    m_queue->setParallel(m_s.parallel);
    m_queue->setRetries(m_s.retries);
    m_queue->setPauseSeconds(m_s.pauseSeconds);
    m_queue->setSpeedWindow(m_s.speedAverageSeconds);
}

void YouTubePage::writeChannelArt(const core::Channel& c)
{
    if (m_engine->isSample() || c.folder().isEmpty()) return;
    // tvshow.nfo only where the channel is a show: a channel of titled videos is a folder of videos.
    if (m_s.writeNfo && c.options.naming == QLatin1String("tv")) core::nfo::writeShow(c);
    if (m_s.saveArt) {
        m_net->saveImage(c.avatarUrl, QDir(c.folder()).filePath(QStringLiteral("poster.jpg")));
        m_net->saveImage(c.bannerUrl, QDir(c.folder()).filePath(QStringLiteral("fanart.jpg")));
    }
}

QList<core::Channel> YouTubePage::channels() const
{
    QList<Channel> out;
    for (const auto& c : m_channels) out << *c;
    return out;
}

void YouTubePage::startDownload()
{
    if (m_preparing) return;   // (for the videos asked for before)
    m_again.clear();
    m_sameJob = false;
    startOnly({});
}

void YouTubePage::startOnly(const QSet<QString>& videoIds)
{
    if (m_queue->state() != core::DownloadQueue::State::Idle || m_preparing) return;
    m_only = videoIds;
    m_preparing = true;
    updateButtons();
    withTools([this] {
        if (m_tools && m_s.autoUpdateTools && !m_tools->busy()) {
            m_afterTools << [this] { beginDownload(); };
            m_tools->updateYtDlp(true);
        } else {
            beginDownload();
        }
    });
}

void YouTubePage::beginDownload()
{
    m_preparing = false;
    if (m_queue->state() != core::DownloadQueue::State::Idle) return;
    m_banner->hide();
    applyEngineOptions();
    QList<core::Job> jobs;
    QStringList noFolder;
    const QSet<QString> only = std::exchange(m_only, {}), again = std::exchange(m_again, {});
    for (const auto& cp : std::as_const(m_channels)) {
        Channel& c = *cp;
        // A kind the channel leaves out (Include) is never downloaded, ticked or not.
        const auto wanted = [&](const Video& v) { return c.wants(v) && (only.isEmpty() || only.contains(v.id)); };
        if (std::none_of(c.videos.cbegin(), c.videos.cend(), wanted)) continue;
        if (m_folderProblems.contains(c.options.folder) && core::folderProblem(c.options.folder).isEmpty())
            m_folderProblems.remove(c.options.folder);   // the drive is there again
        if (!canSaveTo(c)) {
            noFolder << c.name;
            continue;
        }
        for (Video& v : c.videos) {
            if (!wanted(v)) continue;
            core::Job j;
            if (again.contains(v.id)) j.replaces = v.file;
            j.channelId = c.id;
            j.channelName = c.name;
            j.videoId = v.id;
            j.title = v.title;
            j.bytes = v.bytes;
            j.options = c.options;
            j.showFolder = c.folder();
            j.placeOnDay = core::naming::placeOnDay(c, v);
            const core::naming::Clash clash = core::naming::titleClash(c, v);
            j.addDate = clash.date;
            j.addId = clash.id;
            j.target = QDir(c.options.folder).filePath(core::naming::relativeBase(c, v));
            v.status = Status::Waiting;
            v.note.clear();
            jobs << j;
        }
    }
    if (!noFolder.isEmpty()) {
        // Validated on the click too, not only through the disabled button.
        const QString said = QStringLiteral("%1 left out: the Save To folder can't be used. Choose one in Channel Settings.")
                                 .arg(noFolder.size() == 1 ? noFolder.first() + QStringLiteral(" is") : listed(noFolder) + QStringLiteral(" are"));
        logBad(said);
        if (!m_headless) tell(said, QStringLiteral("warn"));
    }
    if (jobs.isEmpty()) {
        updateButtons();
        if (m_headless) {
            log(QStringLiteral("Nothing new to download."));
            finishUnattended(0);
        }
        return;
    }
    m_model->clearProgress();
    m_model->refresh();
    m_slots.clear();
    m_lastRun.clear();
    untell();
    m_queue->setParallel(m_s.parallel);
    log(QStringLiteral("Starting the download: %1 from %2, about %3.")
            .arg(core::fmt::countOf(jobs.size(), QStringLiteral("video"), QStringLiteral("videos")))
            .arg(core::fmt::countOf([&] {
                     QSet<QString> ids;
                     for (const core::Job& j : jobs) ids.insert(j.channelId);
                     return ids.size();
                 }(), QStringLiteral("channel"), QStringLiteral("channels")))
            .arg(core::fmt::size([&] {
                     qint64 b = 0;
                     for (const core::Job& j : jobs) b += j.bytes;
                     return b;
                 }(), m_s.dataUnit)));
    QStringList names;
    for (const core::Job& j : std::as_const(jobs))
        if (!names.contains(j.channelName)) names << j.channelName;
    if (!std::exchange(m_sameJob, false) || m_jobId.isEmpty()) m_jobId = QStringLiteral("youtube/") + QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    m_jobTitle = jobs.size() == 1    ? jobs.first().title
                 : names.size() == 1 ? QStringLiteral("%1, %2").arg(names.first(), few(jobs.size()))
                                     : QStringLiteral("%1 of %2 channels").arg(few(jobs.size()), core::fmt::count(names.size()));
    m_jobOf = jobs.size() == 1 ? names.first() : QString();
    m_queue->start(jobs);
    m_uiTimer.start();
    updateButtons();
    updateProgress();
}

void YouTubePage::pauseDownload()
{
    if (m_queue->state() == core::DownloadQueue::State::Running) {
        m_queue->pause();
        for (const auto& a : m_queue->inWork()) {   // they keep what they have, and say so
            if (Channel* c = channelById(a.job.channelId))
                if (Video* v = c->find(a.job.videoId)) v->status = Status::Waiting;
            m_model->setProgress(a.job.videoId, qMax(0, m_queue->percentOf(a.job.videoId)));
        }
        m_model->setPaused(true);
        log(QStringLiteral("Download paused. Resume carries on where it stopped."));
    } else if (m_queue->state() == core::DownloadQueue::State::Paused) {
        m_model->setPaused(false);
        m_queue->resume();
        log(QStringLiteral("Download resumed."));
    }
    m_model->refresh();
    updateButtons();
    updateProgress();
}

void YouTubePage::stopDownload()
{
    if (m_queue->state() == core::DownloadQueue::State::Idle) return;
    m_stoppedByHand = true;
    m_queue->stop();
}

void YouTubePage::retryFailed()
{
    if (m_queue->state() != core::DownloadQueue::State::Idle) return;
    QSet<QString> ids;
    for (const auto& c : std::as_const(m_channels))
        for (Video& v : c->videos)
            if (v.status == Status::Failed && c->options.includes(v.kind)) {
                v.status = Status::None;
                v.note.clear();
                v.chosen = true;
                ids << v.id;
            }
    if (ids.isEmpty()) return;
    m_model->refresh();
    refreshChannelList();
    updateSummary();
    log(QStringLiteral("%1 to try again.").arg(core::fmt::countOf(ids.size(), QStringLiteral("failed video"), QStringLiteral("failed videos"))));
    m_again.clear();
    m_sameJob = true;
    startOnly(ids);   // only these: what else is chosen waits for Start Download
}

void YouTubePage::onJobStarted(const core::Job& job)
{
    if (Channel* c = channelById(job.channelId))
        if (Video* v = c->find(job.videoId)) v->status = Status::Downloading;
    m_model->setProgress(job.videoId, qMax(0, m_queue->percentOf(job.videoId)));   // (more than 0 after a pause)
    m_model->refreshVideo(job.videoId);
    log(QStringLiteral("Downloading “%1” (%2)…").arg(job.title, job.channelName), true);
}

void YouTubePage::onJobFinished(const core::Job& job, const core::Outcome& o)
{
    m_model->setProgress(job.videoId, -1);
    if (Channel* c = channelById(job.channelId)) {
        core::applyOutcome(*c, job.videoId, o);
        c->toLoad.removeAll(job.videoId);  // (it came, or was tried as often as Settings say)
        if (o.code == core::Outcome::Ok) writeChannelArt(*c);   // tvshow.nfo, poster and background, once
    }
    m_model->refreshVideo(job.videoId);
    if (o.code == core::Outcome::Ok) log(QStringLiteral("Downloaded “%1” (%2).").arg(job.title, job.channelName), true);
    else if (o.code == core::Outcome::Unavailable) log(QStringLiteral("“%1” (%2) isn't available: %3").arg(job.title, job.channelName, o.error));
    else logBad(QStringLiteral("Couldn't download “%1” (%2): %3").arg(job.title, job.channelName, o.error));
    refreshChannelList();
    updateSummary();
    saveChannelsSoon();
}

void YouTubePage::onAllDone(bool stopped)
{
    m_uiTimer.stop();
    if (std::exchange(m_stoppedByHand, false) && stopped) {
        bool any = false;                  // Stop means stop: what checks found stays ticked, and doesn't begin again by itself
        for (const auto& c : std::as_const(m_channels)) any |= !std::exchange(c->toLoad, {}).isEmpty();
        if (any) saveChannelsSoon();
    }
    // Whatever didn't finish goes back to "to download" for the next Start.
    for (const auto& c : std::as_const(m_channels))
        for (Video& v : c->videos)
            if (v.status == Status::Waiting || v.status == Status::Downloading)
                v.status = v.file.isEmpty() ? Status::None : Status::Done;   // (Download Again, stopped: the file from before is there)
    m_model->clearProgress();
    m_model->refresh();
    m_slots.clear();
    refreshChannelList();
    updateSummary();
    const int failed = m_queue->failedCount();
    if (!m_headless) {
        const QString id = m_jobId, size = core::fmt::size(m_queue->bytesDone(), m_s.dataUnit);
        const int came = m_queue->finishedCount();
        const bool one = came + failed == 1;
        if (stopped) Jobs::it()->drop(id);
        else if (failed == 0) Jobs::it()->done(id, one ? QStringLiteral("%1, %2").arg(m_jobOf, size) : QStringLiteral("%1, %2").arg(few(came), size),
                                               one ? QStringLiteral("%1 is downloaded").arg(m_jobTitle) : QStringLiteral("%1 are downloaded").arg(few(came)));
        else Jobs::it()->failed(id, one ? QStringLiteral("It couldn't be downloaded. Activity on the YouTube page says why.")
                                        : QStringLiteral("%1 of %2 couldn't be downloaded. Activity on the YouTube page says why.").arg(core::fmt::count(failed), few(came + failed)),
                                one ? QStringLiteral("%1 wasn't downloaded").arg(m_jobTitle) : QStringLiteral("%1 weren't downloaded").arg(failed == 1 ? QStringLiteral("Some videos") : few(failed)));
    }
    const QString counts = QStringLiteral("%1 downloaded, %2 failed").arg(core::fmt::count(m_queue->finishedCount()), core::fmt::count(failed));
    m_lastRun = (stopped ? QStringLiteral("Download stopped: %1.") : QStringLiteral("Download finished: %1.")).arg(counts);
    if (stopped) {
        log(QStringLiteral("Download stopped: %1. The rest stays chosen for the next one.").arg(counts));
        if (!m_headless) tell(QStringLiteral("Download stopped. The rest stays chosen for the next one."));
    } else {
        log(QStringLiteral("Download finished: %1.").arg(counts));
        if (!m_headless) {
            if (failed == 0) tell(QStringLiteral("Downloaded %1.").arg(few(m_queue->finishedCount())), QStringLiteral("ok"));
            else tell(m_queue->finishedCount() == 0 ? QStringLiteral("%1 couldn't be downloaded: Activity says why.").arg(few(failed))
                                                    : QStringLiteral("Downloaded %1. %2 failed: Activity says why.").arg(few(m_queue->finishedCount()), core::fmt::count(failed)),
                      QStringLiteral("warn"), QStringLiteral("Try Again"), [this] { retryFailed(); });
        }
        if (!m_engine->isSample() && m_queue->finishedCount() > 0) {   // (nothing came: nothing goes)
            for (const auto& c : std::as_const(m_channels)) {
                QStringList stuck, names;
                const QStringList gone = core::keepNewest(*c, &stuck);
                for (const QString& t : gone) names << QStringLiteral("“%1”").arg(t);
                if (names.size() > 5) names = names.mid(0, 4) << QStringLiteral("%1 more").arg(core::fmt::count(gone.size() - 4));
                if (!gone.isEmpty())
                    log(QStringLiteral("%1: %2 went to the Recycle Bin, to keep only the newest %3: %4.")
                            .arg(c->name, core::fmt::countOf(gone.size(), QStringLiteral("older video"), QStringLiteral("older videos")),
                                 core::fmt::count(c->options.keepNewest), listed(names)));
                for (const QString& t : std::as_const(stuck))
                    logBad(QStringLiteral("%1: “%2” is older than the newest %3, but couldn't go to the Recycle Bin: another program has it open, or its drive has no Recycle Bin or too small a one. It's tried again after the next download.")
                               .arg(c->name, t, core::fmt::count(c->options.keepNewest)));
            }
            m_model->refresh();
            refreshChannelList();
            saveChannelsSoon();
        }
        const QString key = secrets::load();
        if (m_s.jellyfinRefresh && m_queue->finishedCount() > 0 && !m_engine->isSample()) {
            const auto said = [this](bool ok, const QString& msg) { log(ok ? msg : QStringLiteral("Jellyfin wasn't refreshed: %1").arg(msg)); };
            if (!key.isEmpty()) m_net->jellyfinRefresh(m_s.jellyfinUrl, key, said);
            else if (!m_jellyfinScan || !m_jellyfinScan(said)) log(QStringLiteral("Jellyfin wasn't asked to refresh: sign in on the Jellyfin page, or add an API key (Settings, Jellyfin)."));
        }
    }
    updateButtons();
    updateProgress();
    if (m_headless) {
        // A moment for the Jellyfin refresh's answer, then the end.
        QTimer::singleShot(3000, this, [this] { finishUnattended(m_queue->failedCount() > 0 ? 1 : 0); });
        return;
    }
    if (!stopped && loadNew()) return;     // (found by a check while this ran)
    if (!stopped && m_s.afterDownload != QLatin1String("nothing")) afterDownload();
}

void YouTubePage::afterDownload()
{
    QString what;
    if (m_s.afterDownload == QLatin1String("quit")) what = QStringLiteral("close " APP_NAME);
    else if (m_s.afterDownload == QLatin1String("sleep")) what = QStringLiteral("put the computer to sleep");
    else if (m_s.afterDownload == QLatin1String("shutdown")) what = QStringLiteral("shut the computer down");
    else return;
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("After Download"));
    auto* v = new QVBoxLayout(&d);
    auto* label = new QLabel;
    label->setWordWrap(true);
    v->addWidget(label);
    auto* buttons = new QDialogButtonBox;
    QPushButton* now = buttons->addButton(QStringLiteral("Do It Now"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    int left = 30;
    auto text = [&] { label->setText(QStringLiteral("The download is finished. In %1 s, " APP_NAME " will %2.").arg(left).arg(what)); };
    text();
    QTimer t;
    t.setInterval(1000);
    connect(&t, &QTimer::timeout, &d, [&] {
        if (--left <= 0) d.accept();
        else text();
    });
    t.start();
    Q_UNUSED(now);
    d.resize(420, d.sizeHint().height());
    if (d.exec() != QDialog::Accepted) {
        log(QStringLiteral("After Download cancelled."));
        return;
    }
    if (m_engine->isSample() && m_s.afterDownload != QLatin1String("quit")) {
        log(QStringLiteral("Preview build: %1 would %2 now; nothing happens in this preview.").arg(QStringLiteral(APP_NAME), what));
        return;
    }
    if (m_s.afterDownload != QLatin1String("quit")) return;
    window()->setProperty("quits", true);    // also when closing it would leave the app beside the clock
    window()->close();
}

void YouTubePage::updateButtons()
{
    const auto st = m_queue->state();
    const bool idle = st == core::DownloadQueue::State::Idle;
    int left = 0, channelsLeft = 0;
    QStringList noFolder;
    for (const auto& c : std::as_const(m_channels)) {
        const int n = c->toDownload();
        left += n;
        channelsLeft += n > 0;
        if (n > 0 && !canSaveTo(*c)) noFolder << c->name;
    }
    m_startBtn->setEnabled(idle && !m_preparing && left > 0 && noFolder.size() < channelsLeft);
    m_pauseBtn->setEnabled(!idle);
    m_pauseBtn->setText(st == core::DownloadQueue::State::Paused ? QStringLiteral("Resume Download") : QStringLiteral("Pause Download"));
    m_pauseBtn->setToolTip(st == core::DownloadQueue::State::Paused
                               ? QStringLiteral("Carries on where the download stopped.")
                               : QStringLiteral("Stops for now and keeps what's half-done, until Resume or until the app closes."));
    m_stopBtn->setEnabled(!idle);
    m_checkBtn->setEnabled(!m_channels.isEmpty() && m_checking.size() < m_channels.size());
    if (m_diskBtn) m_diskBtn->setEnabled(!m_channels.isEmpty() && !m_diskBusy);
    QString note;
    if (m_preparing) {
        note = QStringLiteral("Getting the download tools ready…");
    } else if (idle) {
        if (m_channels.isEmpty()) note = QStringLiteral("Add a channel first.");
        else if (left == 0) note = std::any_of(m_channels.cbegin(), m_channels.cend(), [](const auto& c) { return c->chosenCount() > 0; }) ? QStringLiteral("Every chosen video is downloaded.") : QStringLiteral("Nothing to download: choose videos in the list.");
        else if (!noFolder.isEmpty()) note = QStringLiteral("Choose a Save To folder for %1.").arg(listed(noFolder));
    }
    m_startNote->setText(note);
    m_startNote->setVisible(!note.isEmpty());
    m_startBtn->setToolTip(m_startBtn->isEnabled() ? QStringLiteral("Downloads every chosen video that isn't there yet, from "
                                                                     "every channel, newest first.")
                                                   : note.isEmpty() && !idle ? QStringLiteral("A download is running.") : note);
    m_pauseBtn->setToolTip(!idle ? m_pauseBtn->toolTip() : QStringLiteral("No download is running."));
    m_stopBtn->setToolTip(!idle ? QStringLiteral("Ends the download. Videos not downloaded yet stay chosen for the next one.") : QStringLiteral("No download is running."));
    if (idle) updateProgress();   // how many wait follows every tick and every option

    emit statusChanged();   // the window's header shows the page's status, the sidebar its count
    emit badgeChanged();
}

void YouTubePage::reportJob()
{
    using State = core::DownloadQueue::State;
    const State st = m_queue->state();
    if (st == State::Idle || m_headless) return;     // (how it ended: onAllDone)
    const bool paused = st == State::Paused;
    Jobs::Job j;
    j.id = m_jobId;
    j.page = key();
    j.icon = QStringLiteral("download");
    j.title = m_jobTitle;
    j.state = paused ? Jobs::State::Paused : Jobs::State::Running;
    QStringList l{m_queue->total() == 1 ? m_jobOf
                                        : QStringLiteral("%1 of %2 done").arg(core::fmt::count(qMin(m_queue->total(), m_queue->finishedCount() + m_queue->failedCount())), core::fmt::count(m_queue->total()))};
    if (!paused && m_queue->speed() > 0) l << core::fmt::speed(m_queue->speed(), m_s.speedUnit);
    j.detail = l.join(QStringLiteral(", "));
    if (m_queue->bytesTotal() > 0) j.share = double(m_queue->bytesDone()) / double(m_queue->bytesTotal());
    if (!paused) j.left = m_queue->secondsLeft();
    j.pause = [this] { if (m_queue->state() == State::Running) pauseDownload(); };
    j.resume = [this] { if (m_queue->state() == State::Paused) pauseDownload(); };
    j.stop = [this] { stopDownload(); };
    j.stopTip = QStringLiteral("Stop. What isn't downloaded yet stays chosen for the next download.");
    j.again = [this, id = m_jobId] {
        m_jobId = id;
        retryFailed();
    };
    Jobs::it()->set(this, j);
}

void YouTubePage::updateProgress()
{
    using State = core::DownloadQueue::State;
    reportJob();
    const auto st = m_queue->state();
    const auto& work = m_queue->inWork();
    m_progLines->setRoom(qMax(m_queue->parallel(), int(work.size())));   // room for all of them from the start: the cards stay where they are
    m_progPages->setCurrentIndex(st == State::Idle ? 0 : 1);
    if (st == State::Idle) {
        int left = 0, chans = 0, chosen = 0;
        qint64 bytes = 0;
        for (const auto& c : std::as_const(m_channels)) {
            const int n = c->toDownload();
            left += n;
            chans += n > 0;
            chosen += c->chosenCount();
            bytes += c->bytesToDownload();
        }
        m_idleTitle->setText(!m_toolsLine.isEmpty() ? m_toolsLine : m_lastRun.isEmpty() ? QStringLiteral("Not downloading.") : m_lastRun);
        m_idleLine->setText(left > 0 ? QStringLiteral("%1 waiting in %2, about %3.")
                                           .arg(few(left), core::fmt::countOf(chans, QStringLiteral("channel"), QStringLiteral("channels")), core::fmt::size(bytes, m_s.dataUnit))
                            : m_channels.isEmpty() ? QStringLiteral("Nothing to download yet: add a channel first.")
                            : chosen == 0          ? QStringLiteral("No video is chosen for download.")
                                                   : QStringLiteral("Every chosen video is downloaded."));
        return;
    }
    // Each download keeps its line while it runs; the next one takes the line that became free.
    QStringList ids;
    for (const auto& a : work) {
        ids << a.job.videoId;
        m_model->setProgress(a.job.videoId, qMax(0, m_queue->percentOf(a.job.videoId)));
    }
    for (QString& s : m_slots)
        if (!ids.contains(s)) s.clear();
    for (const QString& id : std::as_const(ids)) {
        if (m_slots.contains(id)) continue;
        const qsizetype free = m_slots.indexOf(QString());
        if (free >= 0) m_slots[free] = id;
        else m_slots << id;
    }
    QStringList lines;
    for (const QString& id : std::as_const(m_slots)) {
        QString line;
        for (const auto& a : work)
            if (a.job.videoId == id) line = QStringLiteral("%1\t%2 · %3").arg(core::fmt::percent(qMax(0, m_queue->percentOf(id))), a.job.channelName, a.job.title);
        lines << line;
    }
    if (ids.isEmpty()) lines = {st == State::Paused ? QStringLiteral("Paused between two videos.") : QStringLiteral("The next video starts in a moment.")};
    m_progLines->setText(lines.join(QLatin1Char('\n')));
    const qint64 total = qMax<qint64>(1, m_queue->bytesTotal());
    m_progBar->setValue(int(qMin<qint64>(1000, m_queue->bytesDone() * 1000 / total)));
    const QString tone = st == State::Paused ? QStringLiteral("muted") : QString();   // gray while it stands still
    if (m_progBar->property("tone").toString() != tone) {
        m_progBar->setProperty("tone", tone);
        m_progBar->style()->unpolish(m_progBar);
        m_progBar->style()->polish(m_progBar);
    }
    const int finished = m_queue->finishedCount() + m_queue->failedCount();
    QStringList stats;
    stats << (st == State::Running ? core::fmt::speed(m_queue->speed(), m_s.speedUnit) : QStringLiteral("Paused"));
    stats << QStringLiteral("%1 of %2 Done").arg(core::fmt::count(qMin(m_queue->total(), finished)), core::fmt::count(m_queue->total()));   // (several run at the same time)
    const qint64 secs = m_queue->secondsLeft();
    if (secs >= 0 && st == State::Running) stats << QStringLiteral("Time Left: %1").arg(core::fmt::timeLeft(secs));
    else if (st == State::Running) stats << QStringLiteral("Time Left: Measuring…");
    if (const QString then = afterWords(m_s.afterDownload); !then.isEmpty()) stats << QStringLiteral("then %1").arg(then);
    m_progStats->setParts(stats, {1});
    m_progBytes->setText(QStringLiteral("%1 of ~%2").arg(core::fmt::size(m_queue->bytesDone(), m_s.dataUnit),
                                                         core::fmt::size(m_queue->bytesTotal(), m_s.dataUnit)));
}

// ---------------------------------------------------------------------------------------------------------------
// Settings, view and the rest

void YouTubePage::openSettings(int page, const QString& option)
{
    SettingsDialog d(m_s, m_engine->isSample(), [this] {
        applyEngineOptions();
        if (m_s.autoCheck) {
            if (!m_autoCheckTimer.isActive() || m_autoCheckTimer.interval() != m_s.autoCheckHours * 3600 * 1000)
                m_autoCheckTimer.start(m_s.autoCheckHours * 3600 * 1000);
        } else {
            m_autoCheckTimer.stop();
        }
        updateButtons();
    }, m_tools, m_net, this, m_shortcuts);
    d.setServerWork(m_serverWork);
    d.showPage(SettingsDialog::Page(page));
    if (!option.isEmpty()) QTimer::singleShot(0, &d, [&d, option] { d.showOption(option); });   // once it is there
    if (d.exec() == QDialog::Accepted) {
        if (d.keyChanged()) {
            if (d.jellyfinKey().isEmpty()) {
                secrets::remove();
                log(QStringLiteral("The Jellyfin API key was removed."));
            } else if (secrets::save(d.jellyfinKey())) {
                log(QStringLiteral("The Jellyfin API key is kept in %1.").arg(secrets::where()));
            } else {
                log(QStringLiteral("Couldn't keep the Jellyfin API key in %1.").arg(secrets::where()));
            }
        }
        saveSettingsSoon();
    }
    if (m_tools) {
        if (auto* yt = qobject_cast<core::YtDlpEngine*>(m_engine)) yt->setTools(m_tools->paths());
    }
}

// This page's part of View > Reset View Options (Settings::resetView() has already put the values back).
void YouTubePage::resetView()
{
    m_cards->resetView();   // folds, locks, columns, the left column's width
    if (m_thumbsAct) {
        const QSignalBlocker b(m_thumbsAct);
        m_thumbsAct->setChecked(m_s.showThumbnails);
    }
    selectData(m_rangeCombo, m_s.uploadedRange);
    applyPreviewRoom();
    m_table->resetColumns();   // widths, order and sort as at the start; Title fills the list again
    m_model->setDataUnit(m_s.dataUnit);
    applyLook();
    updateSummary();
    updateProgress();
    saveSettingsSoon();
}

void YouTubePage::saveSettingsSoon() { m_saveTimer.start(); }

void YouTubePage::saveChannelsSoon()
{
    if (m_engine->isSample()) return;   // the made-up channels are never saved
    m_channelsSaveTimer.start();
}

void YouTubePage::log(const QString& text, bool detailed)
{
    if (m_headless) {   // every line, detailed or not, with the date: the log of an unattended run
        QFile f(QDir(appdata::folder()).filePath(QStringLiteral("update-all.log")));
        if (f.open(QIODevice::Append | QIODevice::Text))
            f.write((QDateTime::currentDateTime().toString(Qt::ISODate) + QStringLiteral("  ") + text + QLatin1Char('\n')).toUtf8());
        fprintf(stdout, "%s\n", text.toLocal8Bit().constData());
        fflush(stdout);
    }
    if (detailed && !m_s.detailedLog) return;
    const QString tone = takeTone();
    m_log->add(text, m_bad ? QStringLiteral("err") : tone);
}

void YouTubePage::logBad(const QString& text)
{
    m_bad = true;
    log(text);
    m_bad = false;
}

void YouTubePage::runUnattended()
{
    m_headless = true;
    log(QStringLiteral("Unattended update: checking %1.").arg(core::fmt::countOf(m_channels.size(), QStringLiteral("channel"), QStringLiteral("channels"))));
    if (m_channels.isEmpty()) {
        finishUnattended(0);
        return;
    }
    QList<int> all;
    for (int i = 0; i < m_channels.size(); ++i) all << i;
    m_startAfterCheck = true;
    checkChannels(all);
}

// The scheduled update was started while the window is open: the window does it.
void YouTubePage::updateAll()
{
    if (m_headless || m_channels.isEmpty()) return;
    log(QStringLiteral("The scheduled update: checking %1.").arg(core::fmt::countOf(m_channels.size(), QStringLiteral("channel"), QStringLiteral("channels"))));
    QList<int> all;
    for (int i = 0; i < m_channels.size(); ++i) all << i;
    m_startAfterCheck = m_queue->state() == core::DownloadQueue::State::Idle;
    checkChannels(all);
}

// A window was opened while the unattended update works: this one makes room, and the window goes on with it.
void YouTubePage::handOver()
{
    if (!m_headless) return;
    log(QStringLiteral(APP_NAME " was opened, so its window goes on with the update."));
    m_startAfterCheck = false;
    m_unattendedWaits = 360;                      // (no waiting for the lengths of the Shorts)
    stopForQuit();
    finishUnattended(0);
}

void YouTubePage::finishUnattended(int code)
{
    if (!m_headless) return;
    // Shorts' lengths and dates still coming in: waited for (up to 3 minutes). Quitting at once cut the lookup short,
    // and every scheduled run would have started it again (2026-12-20).
    bool looking = false;
    if (auto* yt = qobject_cast<core::YtDlpEngine*>(m_engine))
        for (const auto& c : std::as_const(m_channels)) looking = looking || yt->fetchingDetails(c->id);
    if (looking && m_unattendedWaits < 360) {
        if (m_unattendedWaits == 0) log(QStringLiteral("Waiting for the Shorts' lengths and dates before quitting…"));
        ++m_unattendedWaits;
        QTimer::singleShot(500, this, [this, code] { finishUnattended(code); });
        return;
    }
    m_detailsTimer.stop();
    applyDetails();
    m_channelsSaveTimer.stop();
    if (!m_engine->isSample()) core::saveChannels(QDir(appdata::folder()).filePath(QStringLiteral("channels.json")), channels());
    log(QStringLiteral("Unattended update finished (exit code %1).").arg(code));
    emit unattendedDone(code);
}

std::optional<Page::Unfinished> YouTubePage::unfinished()
{
    if (m_queue->state() == core::DownloadQueue::State::Idle) return std::nullopt;
    return Unfinished{QStringLiteral("Stop the YouTube downloads and quit?"), QStringLiteral("Videos that aren't downloaded yet stay chosen for the next time.")};
}

void YouTubePage::stopForQuit()
{
    if (m_queue->state() != core::DownloadQueue::State::Idle) m_queue->stop();
}

void YouTubePage::saveState()
{
    m_table->keepState();
    m_saveTimer.stop();
    if (m_channelsSaveTimer.isActive()) {
        m_channelsSaveTimer.stop();
        if (!m_engine->isSample()) core::saveChannels(QDir(appdata::folder()).filePath(QStringLiteral("channels.json")), channels());
    }
}
