#include "PlayerCards.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "PlayerBox.h"
#include "WrapRow.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
using Kind = DashGrid::Kind;

class Lines : public QStyledItemDelegate {
public:
    explicit Lines(FilmList* l) : QStyledItemDelegate(l), m_l(l) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return {80, o.fontMetrics.height() + 13}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& at) const override
    {
        if (at.row() >= m_l->lines().size()) return;
        const FilmList::Line& line = m_l->lines().at(at.row());
        const bool now = m_l->now() == at.row(), here = (o.state & QStyle::State_MouseOver) || (m_l->hasFocus() && m_l->currentRow() == at.row());
        const QPalette pal = m_l->window()->palette();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect.adjusted(0, 1, 0, -1);
        if (now || here) {
            QColor c = now ? pal.color(QPalette::Highlight) : pal.color(QPalette::WindowText);
            c.setAlphaF(now ? 0.38f : 0.08f);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
            p->drawRoundedRect(r, 5, 5);
        }
        const QColor muted = dash::tone(pal, QStringLiteral("muted")), ink = pal.color(QPalette::WindowText);
        int before = 0;
        for (const FilmList::Line& l : m_l->lines()) before = qMax(before, o.fontMetrics.horizontalAdvance(l.before));
        QRect in = r.adjusted(8, 0, -8, 0);
        if (before > 0) {
            p->setPen(now ? ink : muted);
            p->drawText(in, Qt::AlignLeft | Qt::AlignVCenter, line.before);
            in.setLeft(in.left() + before + 16);
        }
        if (!line.after.isEmpty()) {
            p->setPen(now ? ink : muted);
            p->drawText(in, Qt::AlignRight | Qt::AlignVCenter, line.after);
            in.setRight(in.right() - o.fontMetrics.horizontalAdvance(line.after) - 12);
        }
        p->setPen(ink);
        p->drawText(in, Qt::AlignLeft | Qt::AlignVCenter, o.fontMetrics.elidedText(line.name, Qt::ElideRight, in.width()));
        p->restore();
    }

private:
    FilmList* m_l;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The film's place

PlayerSlot::PlayerSlot(Player& p, const QString& page, QWidget* parent) : QWidget(parent), m_p(&p), m_page(page)
{
    setMinimumSize(200, 120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    p.addSlot(this);
    connect(&p, &Player::changed, this, [this] {
        setCursor(m_p && m_p->inCorner() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    });
}

PlayerSlot::~PlayerSlot()
{
    if (!m_p || !m_p->box() || m_p->box()->parentWidget() != this) return;
    m_p->rest();                                              // (it isn't this page's to take along)
    m_p->placeSoon();                                         // a film that still plays goes on in the corner
}

void PlayerSlot::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    p.drawRoundedRect(rect(), 6, 6);
    if (!m_p || (m_p->box() && m_p->box()->parentWidget() == this && m_p->box()->isVisible())) return;
    p.setPen(QColor(255, 255, 255, 150));
    p.drawText(rect(), Qt::AlignCenter, m_p->isFull() ? q("It plays on the whole screen.") : m_p->inCorner() ? q("It plays in the corner. Click here to bring it back.") : QString());
}

void PlayerSlot::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()) && m_p && m_p->inCorner()) m_p->goBack();
}

void PlayerSlot::resizeEvent(QResizeEvent*)
{
    setMaximumHeight(qMax(minimumHeight(), width() * 9 / 16));   // the shape of a film: no black bars above and below it
    if (m_p && m_p->box() && m_p->box()->parentWidget() == this) m_p->box()->setGeometry(rect());
}

void PlayerSlot::showEvent(QShowEvent*)
{
    if (m_p) m_p->placeSoon();
}

void PlayerSlot::hideEvent(QHideEvent*)
{
    if (m_p) m_p->placeSoon();
}

// ---------------------------------------------------------------------------------------------------------------
// A list of chapters or films

FilmList::FilmList(QWidget* parent) : QListWidget(parent)
{
    setObjectName(q("filmList"));
    setFrameShape(QFrame::NoFrame);
    setStyleSheet(q("QListWidget#filmList { background: transparent; border: none; padding: 0; }"));
    viewport()->setAutoFillBackground(false);
    setItemDelegate(new Lines(this));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSelectionMode(QAbstractItemView::NoSelection);
    setMouseTracking(true);
    setUniformItemSizes(true);
    viewport()->setCursor(Qt::PointingHandCursor);
    const auto choose = [this](QListWidgetItem* i) {
        const int r = row(i);
        if (r >= 0 && r < m_lines.size()) emit chosen(m_lines.at(r).key);
    };
    connect(this, &QListWidget::itemClicked, this, [this, choose](QListWidgetItem* i) {
        emit clickedOn();
        choose(i);
    });
    auto* enter = new QShortcut(QKeySequence(Qt::Key_Return), this, nullptr, nullptr, Qt::WidgetShortcut);
    connect(enter, &QShortcut::activated, this, [this, choose] { if (currentItem()) choose(currentItem()); });
}

void FilmList::setLines(const QList<Line>& l)
{
    if (l == m_lines) return;
    const int at = verticalScrollBar()->value();
    m_lines = l;
    clear();
    for (const Line& one : l) {
        auto* i = new QListWidgetItem(QStringList{one.before, one.name, one.after}.join(QLatin1Char(' ')).simplified(), this);
        i->setToolTip(one.name);
    }
    m_now = -1;
    verticalScrollBar()->setValue(at);
}

void FilmList::setNow(int row)
{
    if (row == m_now) return;
    m_now = row;
    viewport()->update();
    if (row >= 0 && !underMouse() && !hasFocus()) scrollToItem(item(row));
}

void FilmList::leaveEvent(QEvent* e)
{
    QListWidget::leaveEvent(e);
    viewport()->update();
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

PlayerCards::PlayerCards(Dashboard* board, Player& p, const QString& page) : QObject(board), m_board(board), m_p(p), m_page(page)
{
    board->grid()->setRowHeights(44, 64);
    board->add(Kind{.id = q("film"), .name = q("Now Playing"), .usual = QRect(0, 0, 8, 12), .least = QSize(4, 5), .fill = [this](QVBoxLayout* l) {
        m_slot = new PlayerSlot(m_p, m_page);
        l->addWidget(m_slot, 1000);
        l->addSpacing(8);
        m_title = new QLabel;
        m_title->setObjectName(q("filmTitle"));
        m_title->setTextFormat(Qt::RichText);
        m_title->setWordWrap(true);
        l->addWidget(m_title);
        m_about = new QLabel;
        m_about->setObjectName(q("muted"));
        m_about->setTextFormat(Qt::PlainText);
        m_about->setWordWrap(true);
        l->addWidget(m_about);
        auto* row = new QWidget;
        m_row = new WrapRow(8);
        row->setLayout(m_row);
        l->addWidget(row);
        l->addStretch(1);
        showFilm();
    }, .low = 8});
    board->add(Kind{.id = q("sound"), .name = q("Sound and Subtitles"), .usual = QRect(8, 0, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        auto* in = new QWidget;
        auto* form = new QFormLayout(in);
        form->setContentsMargins(0, 0, 0, 0);
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(8);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        for (const auto& [id, name] : {std::pair{"subtitles", "Subtitles"}, {"sound", "Sound"}, {"quality", "Quality"}, {"speed", "Speed"}}) {
            auto* b = new QComboBox;
            b->setObjectName(QStringLiteral("player_") + q(id) + q("_box"));
            b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            b->setMinimumContentsLength(6);
            b->setAccessibleName(q(name));
            b->view()->viewport()->installEventFilter(this);
            form->addRow(q(name), b);
            m_boxes.insert(q(id), b);
            connect(b, &QComboBox::activated, this, [this, b, id = q(id)] {
                const QString key = b->currentData().toString();
                if (id == QLatin1String("subtitles")) m_p.setSubtitle(key);
                else if (id == QLatin1String("sound")) m_p.setSound(key);
                else if (id == QLatin1String("quality")) m_p.setQuality(key);
                else m_p.setSpeed(key);
                if (std::exchange(m_pointed, false)) giveKeys();
            });
        }
        l->addWidget(dash::scrolled(in), 1);
        showBoxes();
    }});
    board->add(Kind{.id = q("chapters"), .name = q("Chapters"), .usual = QRect(8, 4, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        l->addWidget(m_chapters = new FilmList, 1);
        connect(m_chapters, &FilmList::chosen, this, [this](const QString& key) { m_p.goTo(key.toDouble()); });
        connect(m_chapters, &FilmList::clickedOn, this, &PlayerCards::giveKeys);
        showLists();
    }});
    board->add(Kind{.id = q("next"), .name = q("Up Next"), .usual = QRect(8, 8, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        l->addWidget(m_next = new FilmList, 1);
        connect(m_next, &FilmList::chosen, this, [this](const QString& key) { m_p.next(key); });
        connect(m_next, &FilmList::clickedOn, this, &PlayerCards::giveKeys);
        showLists();
    }});
    connect(&p, &Player::changed, this, &PlayerCards::refresh);
    connect(&p, &Player::filmChanged, this, &PlayerCards::refresh);
    connect(&p, &Player::moved, this, [this] {
        if (m_chapters && mine()) m_chapters->setNow(m_p.chapterAt(m_p.at()));
    });
}

bool PlayerCards::mine() const { return m_p.film() && (m_page == m_p.film()->page() || (m_page.isEmpty() && m_p.film()->page() != QLatin1String("jellyfin"))); }

// After a click beside the film the next Space still pauses it.
void PlayerCards::giveKeys()
{
    if (m_slot && m_p.box() && m_p.box()->parentWidget() == m_slot) m_p.box()->setFocus();
}

bool PlayerCards::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonRelease) m_pointed = true;
    if (e->type() == QEvent::Show || e->type() == QEvent::KeyPress) m_pointed = false;
    return QObject::eventFilter(o, e);
}

void PlayerCards::refresh()
{
    showFilm();
    showBoxes();
    showLists();
    if (m_slot) m_slot->update();
}

void PlayerCards::showFilm()
{
    if (!m_title) return;
    FilmSource* f = mine() ? m_p.film() : nullptr;
    if (!f) return;                                           // (what played last keeps its words)
    const QString muted = dash::tone(m_title->window()->palette(), q("muted")).name();
    const QString title = QStringLiteral("<span style='font-size:14pt; font-weight:600'>%1</span>%2")
                              .arg(f->title().toHtmlEscaped(), f->beside().isEmpty() ? QString() : QStringLiteral("&nbsp; <span style='font-size:12pt; color:%1'>%2</span>").arg(muted, f->beside().toHtmlEscaped()));
    if (m_title->text() != title) m_title->setText(title);
    const QString about = f->about().simplified();
    // Three lines of it at most: the film keeps the room.
    const int room = qMax(200, m_about->width()) * 3 - 60;
    const QString cut = m_about->fontMetrics().elidedText(about, Qt::ElideRight, room);
    if (m_about->text() != cut) {
        m_about->setText(cut);
        m_about->setToolTip(cut == about ? QString() : about);
    }
    m_about->setVisible(!about.isEmpty());
    const QList<FilmSource::Act> acts = f->acts();
    QStringList ids;
    for (const FilmSource::Act& a : acts) ids << a.id;
    for (const QString& id : m_buttons.keys()) m_buttons.value(id)->setVisible(ids.contains(id));
    for (const FilmSource::Act& a : acts) {
        QPushButton*& b = m_buttons[a.id];
        if (!b) {
            b = new QPushButton;
            b->setObjectName(q("film_") + a.id);
            b->setFocusPolicy(Qt::TabFocus);                  // (clicked, it doesn't take Space from the film)
            m_row->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, id = a.id, b] {
                if (!mine()) return;
                for (const FilmSource::Act& now : m_p.film()->acts()) {
                    if (now.id != id) continue;
                    if (now.run) return now.run();
                    auto* m = new QMenu(b);
                    m->setAttribute(Qt::WA_DeleteOnClose);
                    m->setToolTipsVisible(true);
                    now.fill(m);
                    return m->popup(b->mapToGlobal(QPoint(0, b->height() + 2)));
                }
            });
        }
        if (b->text() != a.text) b->setText(a.text);
        b->setToolTip(a.tip);
        b->show();
    }
}

void PlayerCards::showBoxes()
{
    if (m_boxes.isEmpty()) return;
    const bool film = mine() && m_p.step() != Player::Fetching && m_p.step() != Player::Failed;
    const auto fill = [&](const char* id, const QList<Player::Choice>& all, const QString& none) {
        QComboBox* b = m_boxes.value(q(id));
        if (b->view() && b->view()->isVisible()) return;      // (open just now)
        QList<Player::Choice> l = all;
        const bool any = film && !l.isEmpty();
        if (l.isEmpty()) l << Player::Choice{{}, none, {}, true};
        QStringList now, want;
        for (int i = 0; i < b->count(); ++i) now << b->itemData(i).toString() + b->itemText(i);
        for (const Player::Choice& c : std::as_const(l)) want << c.key + c.name;
        const QSignalBlocker quiet(b);
        if (now != want) {
            b->clear();
            for (const Player::Choice& c : std::as_const(l)) b->addItem(c.name, c.key);
        }
        for (int i = 0; i < l.size(); ++i) {
            b->setItemData(i, l.at(i).whyNot.isEmpty() ? QVariant() : l.at(i).whyNot, Qt::ToolTipRole);
            b->setItemData(i, l.at(i).whyNot.isEmpty() ? QVariant() : QVariant(0), Qt::UserRole - 1);   // (greyed out)
            if (l.at(i).chosen && b->currentIndex() != i) b->setCurrentIndex(i);
        }
        b->setEnabled(any && l.size() > 1);
        b->setToolTip(!film ? q("Nothing plays now.") : l.size() < 2 ? q("There is only this one.") : QString());
    };
    const QList<Player::Choice> nothing;
    fill("subtitles", film ? m_p.subtitles() : nothing, q("Off"));
    fill("sound", film ? m_p.sounds() : nothing, q("None"));
    fill("quality", film ? m_p.qualities() : nothing, q("Original"));
    fill("speed", Player::speeds(m_p.engine() ? m_p.engine()->speed() : 1), q("Normal"));
}

void PlayerCards::showLists()
{
    const bool film = mine();
    const QList<VideoEngine::Chapter> chapters = film ? m_p.chapters() : QList<VideoEngine::Chapter>();
    const QList<FilmSource::Next> next = film ? m_p.film()->next() : QList<FilmSource::Next>();
    if (m_chapters && (film || m_p.film() == nullptr)) {
        QList<FilmList::Line> l;
        for (int i = 0; i < chapters.size(); ++i) {
            const VideoEngine::Chapter& c = chapters.at(i);
            l << FilmList::Line{QString::number(c.at, 'f', 3), PlayerBox::clock(c.at), c.title.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : c.title, {}};
        }
        m_chapters->setLines(l);
        m_chapters->setNow(m_p.chapterAt(m_p.at()));
    }
    if (m_next) {
        QList<FilmList::Line> l;
        for (const FilmSource::Next& n : next) l << FilmList::Line{n.id, {}, n.name, n.text};
        m_next->setLines(l);
    }
    m_board->grid()->setAway(q("chapters"), chapters.size() < 2);
    m_board->grid()->setAway(q("next"), next.isEmpty());
}

// ---------------------------------------------------------------------------------------------------------------
// The page of a file

FilmPage::FilmPage(Settings& s, Player& p, QWidget* parent) : Page(parent), m_p(p)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 10, 12, 12);
    v->setSpacing(8);
    auto* row = new QHBoxLayout;
    row->setSpacing(4);
    m_back = new QToolButton;
    m_back->setObjectName(q("crumb"));
    m_back->setText(q("Back"));
    m_back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_back->setToolTip(q("The film goes on in the corner."));
    m_back->setCursor(Qt::PointingHandCursor);
    connect(m_back, &QToolButton::clicked, this, &FilmPage::backWanted);
    row->addWidget(m_back);
    row->addSpacing(12);
    m_place = new QToolButton;
    m_place->setObjectName(q("crumb"));
    m_place->setCursor(Qt::PointingHandCursor);
    connect(m_place, &QToolButton::clicked, this, &FilmPage::backWanted);
    row->addWidget(m_place);
    auto* arrow = new QLabel(q("›"));
    arrow->setObjectName(q("muted"));
    row->addWidget(arrow);
    m_name = new QLabel;
    m_name->setTextFormat(Qt::PlainText);
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont bold = m_name->font();
    bold.setWeight(QFont::DemiBold);
    m_name->setFont(bold);
    m_name->setContentsMargins(6, 0, 0, 0);
    row->addWidget(m_name, 1);
    v->addLayout(row);
    m_board = new Dashboard(s, q("player"));
    m_cards = new PlayerCards(m_board, p, {});
    m_board->start();
    connect(m_board, &Dashboard::changed, this, &FilmPage::settingsChanged);
    v->addWidget(m_board, 1);
    for (const QKeySequence& k : {QKeySequence(Qt::ALT | Qt::Key_Left), QKeySequence(Qt::Key_Back)})
        connect(new QShortcut(k, this), &QShortcut::activated, this, &FilmPage::backWanted);
    for (const Qt::Key k : {Qt::Key_Escape, Qt::Key_Backspace})   // as on Jellyfin's page
        connect(new QShortcut(QKeySequence(k), this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated, this, &FilmPage::backWanted);
    connect(&p, &Player::filmChanged, this, &FilmPage::showHead);
    showHead();
}

void FilmPage::setFrom(const Page* page)
{
    m_from = page ? page->title() : QString();
    m_status = page ? page->statusText() : QString();
    m_tone = page ? page->statusTone() : QString();
    showHead();
}

void FilmPage::showHead()
{
    m_back->setIcon(icons::icon(q("back"), palette().color(QPalette::WindowText), 16));
    m_place->setText(m_from);
    if (m_p.film()) {
        m_name->setText(m_p.film()->title());
        m_name->setToolTip(m_p.film()->title());
    }
}

void FilmPage::takeKeyboard()
{
    if (m_p.box()) m_p.box()->setFocus();
}

void FilmPage::setCardsLocked(bool locked) { m_board->setLocked(locked); }
void FilmPage::resetView() { m_board->resetView(); }
