#include "PlayerBox.h"

#include "CardSnap.h"

#include "FileIcons.h"
#include "Player.h"
#include "Themes.h"
#include "VideoView.h"

#include <QAbstractButton>
#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "SeekLine.h"

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

QColor accent()
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QStringLiteral("accent"))) : QColor(0x3B, 0x82, 0xF6);
}

// Over a film: white, whatever theme there is. They fade together with their box.
class OverButton : public QAbstractButton {
public:
    OverButton(PlayerBox* box, const QString& icon, const QString& tip, const QString& number = {}) : QAbstractButton(box), m_box(box), m_icon(icon), m_number(number)
    {
        setFixedSize(34, 34);
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        setMouseTracking(true);
        say(tip);
    }
    void say(const QString& tip)
    {
        setToolTip(tip);
        setAccessibleName(tip.section(QLatin1String(" ("), 0, 0));
    }
    void setIconName(const QString& icon)
    {
        if (m_icon == icon) return;
        m_icon = icon;
        update();
    }
    QString iconName() const { return m_icon; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(m_box->fade() * (isEnabled() ? 1 : 0.4));
        if (isEnabled() && (underMouse() || isChecked())) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, isDown() ? 64 : 40));
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 7, 7);
        }
        const double px = 21;
        const QRectF at((width() - px) / 2.0, (height() - px) / 2.0, px, px);
        icons::paint(&p, m_icon, at, Qt::white, m_icon == QLatin1String("play"));
        if (!m_number.isEmpty()) {
            QFont f = font();
            f.setPixelSize(8);
            f.setWeight(QFont::Bold);
            p.setFont(f);
            p.setPen(Qt::white);
            p.drawText(at.adjusted(0, 1.6, 0, 1.6), Qt::AlignCenter, m_number);
        }
    }

private:
    PlayerBox* m_box;
    QString m_icon, m_number;
};

constexpr int kRound = 6;

// The dark ground under the controls, softly beginning.
class Chrome : public QWidget {
public:
    explicit Chrome(PlayerBox* box) : QWidget(box), m_box(box) { setAttribute(Qt::WA_TransparentForMouseEvents); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        if (m_box->says()) p.fillRect(rect(), QColor(0, 0, 0, 140));   // words in the middle can be read on any picture
        p.setOpacity(m_box->fade());
        const auto shade = [&](const QRect& r, bool down) {
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(down ? 0 : 1, QColor(0, 0, 0, 0));
            g.setColorAt(down ? 1 : 0, QColor(0, 0, 0, 205));
            p.fillRect(r, g);
        };
        if (m_box->shape() == PlayerBox::Corner) p.fillRect(rect(), QColor(0, 0, 0, 90));
        else shade(QRect(0, qMax(0, height() - 128), width(), qMin(height(), 128)), true);
        if (m_box->shape() == PlayerBox::Full) return shade(QRect(0, 0, width(), 90), false);
        // Round corners like every card's. In the corner of the window it has an edge of its own.
        p.setOpacity(1);
        p.setRenderHint(QPainter::Antialiasing);
        const bool corner = m_box->shape() == PlayerBox::Corner;
        const QRectF r = QRectF(rect());
        QPainterPath out, in;
        out.addRect(r);
        in.addRoundedRect(r, kRound, kRound);
        p.fillPath(out.subtracted(in), QColor(themes::now()->c(corner ? "border" : "card")));
        if (!corner) return;
        p.setPen(QPen(QColor(themes::now()->c("border")), 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), kRound, kRound);
    }

private:
    PlayerBox* m_box;
};

}  // namespace

PlayerBox::PlayerBox(Player& p) : m_p(p)
{
    setObjectName(q("playerBox"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(q("Player"));
    m_view = new VideoView(this);
    m_view->setAttribute(Qt::WA_TransparentForMouseEvents);
    // In the corner of the window it is made larger or smaller as a card is: by the mark at its lower right.
    auto* mark = new CardCorner(this);
    mark->setWhat(q("film"));
    mark->pressed = [this](const QPoint& at) {
        m_was = geometry();
        m_pressed = at;
    };
    mark->moving = [this](const QPoint& at, bool) {
        const QWidget* in = parentWidget();
        const int most = qMax(240, qMin(in->width() / 2, in->height() * 16 / 9)), wide = qBound(240, m_was.width() + at.x() - m_pressed.x(), most);
        QRect r(m_was.topLeft(), QSize(wide, wide * 9 / 16));
        r.moveRight(qMin(r.right(), in->width() - 1));        // (at the window's edge it grows to the other side)
        r.moveBottom(qMin(r.bottom(), in->height() - 1));
        setGeometry(r);
    };
    mark->done = [this](bool back) {
        if (back) setGeometry(m_was);
        else keepPlace();
    };
    mark->follow([this] { return m_shape == Corner; });
    m_cover = new QLabel(this);
    m_cover->setAlignment(Qt::AlignCenter);
    m_cover->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_cover->hide();
    m_chrome = new Chrome(this);
    const auto add = [this](const char* id, const char* icon, const char* tip, const char* number, std::function<void()> run) {
        auto* b = new OverButton(this, q(icon), q(tip), q(number));
        b->setObjectName(QStringLiteral("player_") + q(id));
        b->installEventFilter(this);
        connect(b, &QAbstractButton::clicked, this, [this, run] {
            wake();
            run();
        });
        m_buttons.insert(q(id), b);
        return b;
    };
    add("play", "pause", "Pause (Space)", "", [this] { m_p.toggle(); });
    add("rewind", "rewind", "10 seconds back (Left)", "10", [this] { m_p.skip(-10); });
    add("skip", "skip", "30 seconds on (Right)", "30", [this] { m_p.skip(30); });
    add("volume", "volume", "Mute (M)", "", [this] { m_p.setMuted(!m_p.settings().playerMuted); });
    add("captions", "captions", "Subtitles", "", [this] { popup(button(q("captions")), [this](QMenu* m) { fillCaptions(m); }); });
    add("sound", "music", "Sound", "", [this] { popup(button(q("sound")), [this](QMenu* m) { fillSounds(m); }); });
    add("settings", "settings", "Speed and more", "", [this] { popup(button(q("settings")), [this](QMenu* m) { fillSettings(m); }); });
    add("corner", "corner", "Small player in the corner", "", [this] { m_p.toCorner(); });
    add("full", "fullscreen", "Full screen (F)", "", [this] { m_p.setFull(!m_p.isFull()); });
    add("close", "close", "Close the player", "", [this] { m_p.close(); });

    m_seek = new SeekLine(this);
    m_seek->setObjectName(q("player_seek"));
    m_seek->setAccessibleName(q("Place in the Film"));
    m_seek->installEventFilter(this);
    connect(m_seek, &SeekLine::wanted, this, [this](double share, bool done) {
        wake();
        m_p.seek(share * m_p.length(), done);
    });
    m_seek->words = [this](double share) {
        const double at = share * m_p.length();
        const int c = m_p.chapterAt(at);
        const QString name = c >= 0 ? m_p.chapters().at(c).title : QString();
        return name.isEmpty() ? clock(at) : QStringLiteral("%1, %2").arg(clock(at), name);
    };
    m_volume = new SeekLine(this);
    m_volume->setObjectName(q("player_volume"));
    m_volume->setAccessibleName(q("Volume"));
    m_volume->setQuiet(true);
    m_volume->installEventFilter(this);
    m_volume->words = [](double share) { return QStringLiteral("%1%").arg(qRound(share * 100)); };
    connect(m_volume, &SeekLine::wanted, this, [this](double share, bool) {
        wake();
        m_p.setVolume(qRound(share * 100));
    });
    const auto text = [this](int px, bool bold) {
        auto* l = new QLabel(this);
        l->setObjectName(q("overFilm"));                      // (the style sheet leaves it alone)
        QFont f = font();
        f.setPixelSize(px);
        if (bold) f.setWeight(QFont::DemiBold);
        l->setFont(f);
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
        return l;
    };
    m_time = text(13, false);
    m_title = text(14, true);

    m_middle = new QWidget(this);
    m_middle->setObjectName(q("playerMiddle"));
    auto* v = new QVBoxLayout(m_middle);
    v->setContentsMargins(18, 14, 18, 14);
    v->setSpacing(10);
    m_words = text(14, true);
    m_small = text(13, false);
    for (QLabel* l : {m_words, m_small}) {
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignCenter);
        v->addWidget(l);
    }
    m_bar = new QProgressBar;
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(6);
    v->addWidget(m_bar);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    m_first = new QPushButton;
    m_first->setObjectName(q("primary"));
    m_second = new QPushButton;
    for (QPushButton* b : {m_first, m_second}) {
        b->setFocusPolicy(Qt::TabFocus);
        row->addWidget(b);
    }
    row->addStretch(1);
    v->addLayout(row);
    connect(m_first, &QPushButton::clicked, this, [this] {
        if (m_p.step() == Player::Over && m_p.countdown() > 0) m_p.next();
        else m_p.again();
    });
    connect(m_second, &QPushButton::clicked, this, [this] {
        if (m_p.step() == Player::Over && m_p.countdown() > 0) m_p.stay();
        else if (m_p.step() == Player::Over) m_p.next();
        else m_p.close();
    });

    m_fading.setDuration(160);
    connect(&m_fading, &QVariantAnimation::valueChanged, this, [this](const QVariant& x) {
        m_fade = x.toDouble();
        const bool there = m_fade > 0.01;
        for (QAbstractButton* b : std::as_const(m_buttons)) b->update();
        for (QLabel* l : {m_time, m_title}) l->update();
        m_seek->setFade(m_fade);
        m_volume->setFade(m_fade);
        m_chrome->update();
        colorWords();
        if (m_shape == Full) setCursor(there ? Qt::ArrowCursor : Qt::BlankCursor);
    });
    m_rest.setSingleShot(true);
    m_rest.setInterval(2600);
    connect(&m_rest, &QTimer::timeout, this, [this] {
        if (rests()) fadeTo(0);
        else m_rest.start();
    });
    connect(&m_p, &Player::changed, this, &PlayerBox::showState);
    connect(&m_p, &Player::moved, this, &PlayerBox::showTime);
    colorWords();
    showState();
}

// White on the picture in every theme, and gone with the controls.
void PlayerBox::colorWords()
{
    QPalette pal;
    pal.setColor(QPalette::WindowText, QColor(255, 255, 255, int(255 * m_fade)));
    for (QLabel* l : {m_time, m_title}) l->setPalette(pal);
    pal.setColor(QPalette::WindowText, Qt::white);
    for (QLabel* l : {m_words, m_small}) l->setPalette(pal);
}

void PlayerBox::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    // Another theme gives every label its own color, also these: after that they get theirs back.
    if (e->type() == QEvent::StyleChange) QMetaObject::invokeMethod(this, &PlayerBox::colorWords, Qt::QueuedConnection);
}

void PlayerBox::engineCame() { m_view->setEngine(m_p.engine()); }
void PlayerBox::setPicture(const QImage& i) { m_view->setPicture(i); }
bool PlayerBox::says() const { return !m_middle->isHidden(); }
QAbstractButton* PlayerBox::button(const QString& id) const { return m_buttons.value(id); }

QString PlayerBox::clock(double seconds)
{
    const int s = qMax(0, int(seconds));
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0')) : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

void PlayerBox::setShape(Shape s)
{
    const bool other = m_shape != s;
    m_shape = s;
    if (s != Full) unsetCursor();
    auto* full = static_cast<OverButton*>(button(q("full")));
    full->setIconName(s == Full ? q("windowed") : q("fullscreen"));
    full->say(s == Full ? q("Leave full screen (Esc)") : q("Full screen (F)"));
    m_seek->setThin(s == Corner);
    arrange();
    showState();
    if (other) wake();
    CardCorner::of(this)->look();
}

// ---------------------------------------------------------------------------------------------------------------
// What is where

void PlayerBox::resizeEvent(QResizeEvent*) { arrange(); }

void PlayerBox::arrange()
{
    const QRect r = rect();
    m_view->setGeometry(r);
    m_cover->setGeometry(r);
    m_chrome->setGeometry(r);
    const auto show = [this](const char* id, bool on) { button(q(id))->setVisible(on); };
    const auto put = [this](const char* id, int x, int y) { button(q(id))->move(x, y); };
    if (m_shape == Corner) {
        for (const char* id : {"volume", "captions", "sound", "settings", "corner"}) show(id, false);
        for (const char* id : {"play", "rewind", "skip", "full", "close"}) show(id, true);
        m_volume->hide();
        m_time->hide();
        m_title->setVisible(true);
        m_title->setGeometry(12, 6, qMax(0, r.width() - 12 - 80), 28);
        put("close", r.width() - 38, 3);
        put("full", r.width() - 74, 3);
        const int y = r.height() - 48, x = r.width() / 2;
        put("rewind", x - 17 - 44, y);
        put("play", x - 17, y);
        put("skip", x - 17 + 44, y);
        m_seek->setGeometry(0, r.height() - m_seek->height(), r.width(), m_seek->height());
    } else {
        const int side = m_shape == Full ? 28 : r.width() < 420 ? 8 : 14, bottom = m_shape == Full ? 18 : 6;
        const int y = r.height() - bottom - 34;
        show("close", false);
        int x = side;
        for (const char* id : {"play", "rewind", "skip", "volume"}) {
            const bool fits = r.width() >= 330 || (q(id) != QLatin1String("rewind") && q(id) != QLatin1String("skip"));
            show(id, fits);
            if (!fits) continue;
            put(id, x, y);
            x += 38;
        }
        const bool slider = r.width() >= 470;
        m_volume->setVisible(slider);
        if (slider) {
            m_volume->setGeometry(x, y + (34 - m_volume->height()) / 2, 76, m_volume->height());
            x += 84;
        }
        int right = r.width() - side;
        for (const char* id : {"full", "corner", "settings", "sound", "captions"}) {
            const bool fits = r.width() >= 400 || (q(id) != QLatin1String("sound") && q(id) != QLatin1String("corner"));
            show(id, fits);
            if (!fits) continue;
            right -= 34;
            put(id, right, y);
            right -= 4;
        }
        m_time->setGeometry(x + 6, y, qMax(0, right - x - 6), 34);
        m_time->setVisible(m_time->width() >= m_time->sizeHint().width() || m_time->width() > 90);
        m_seek->setGeometry(side, y - m_seek->height() + 6, r.width() - 2 * side, m_seek->height());
        m_title->setVisible(m_shape == Full);
        m_title->setGeometry(side, 14, r.width() - 2 * side, 34);
    }
    putMiddle();
    makeRoom();
    m_view->lower();
    m_cover->stackUnder(m_chrome);
    if (m_shape != Corner) return clearMask();
    QPainterPath round;                                       // (what is under its corners is any page)
    round.addRoundedRect(QRectF(r), kRound, kRound);
    setMask(QRegion(round.toFillPolygon().toPolygon()));
}

// The words and buttons in its middle.
void PlayerBox::putMiddle()
{
    m_middle->setFixedWidth(qMax(120, qMin(width() - 16, 460)));
    QLayout* l = m_middle->layout();
    l->invalidate();
    const int high = l->hasHeightForWidth() ? l->totalHeightForWidth(m_middle->width()) : l->totalSizeHint().height();   // (buttons alone have no words to break)
    m_middle->setFixedHeight(qMax(0, high));
    m_middle->move((width() - m_middle->width()) / 2, qMax(0, (height() - high) / 2 - (m_shape == Corner ? 0 : 14)));
}

void PlayerBox::showState()
{
    const Player::Step step = m_p.step();
    const bool playing = step == Player::Playing, over = step == Player::Over, soon = over && m_p.countdown() > 0;
    auto* play = static_cast<OverButton*>(button(q("play")));
    const bool paused = !playing || m_p.paused();
    play->setIconName(over ? q("refresh") : paused ? q("play") : q("pause"));
    play->say(over ? q("Play again (Space)") : paused ? q("Play (Space)") : q("Pause (Space)"));
    play->setEnabled(playing || over);
    for (const char* id : {"rewind", "skip"}) button(q(id))->setEnabled(playing || over);
    for (const char* id : {"captions", "sound", "settings"}) button(q(id))->setEnabled(playing || step == Player::Opening || over);
    m_seek->setEnabled((playing || over) && m_p.length() > 0);
    const bool muted = m_p.settings().playerMuted;
    auto* volume = static_cast<OverButton*>(button(q("volume")));
    volume->setIconName(muted || m_p.settings().playerVolume == 0 ? q("muted") : q("volume"));
    volume->say(muted ? q("Sound on (M)") : q("Mute (M)"));
    m_volume->setShare(muted ? 0 : qMin(1.0, m_p.settings().playerVolume / 100.0));
    QList<double> marks;
    if (m_p.length() > 0)
        for (const VideoEngine::Chapter& c : m_p.chapters())
            if (c.at > 0.5 && c.at < m_p.length() - 0.5) marks << c.at / m_p.length();
    m_seek->setMarks(marks);

    const FilmSource* f = m_p.film();
    const QString title = !f ? QString() : f->beside().isEmpty() ? f->title() : QStringLiteral("%1, %2").arg(f->title(), f->beside());
    m_title->setText(QFontMetrics(m_title->font()).elidedText(title, Qt::ElideRight, qMax(60, m_title->width())));
    QPixmap cover;
    if (f && f->isSound()) {
        const qreal dpr = devicePixelRatioF();
        const int px = qMax(60, qMin(width(), height()) * 3 / 4);
        cover = const_cast<FilmSource*>(f)->cover(QSize(px, px) * dpr);
        if (!cover.isNull()) {
            cover = cover.scaled(QSize(px, px) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            cover.setDevicePixelRatio(dpr);
        }
    }
    m_cover->setPixmap(cover);
    m_cover->setVisible(!cover.isNull());

    QString words, small, first, second;
    const QList<FilmSource::Next> next = over && f ? f->next() : QList<FilmSource::Next>();
    if (step == Player::Nothing) words = q("Nothing plays now.");
    else if (step == Player::Fetching) {
        words = m_p.words();
        small = q("Only this once. It's kept for every film after this one.");
        second = q("Cancel");
    } else if (step == Player::Failed) {
        words = m_p.words();
        first = q("Try Again");
        second = q("Close");
    } else if (soon) {
        const QString when = m_p.countdown() == 1 ? q("in 1 second") : QStringLiteral("in %1 seconds").arg(m_p.countdown());
        words = m_shape == Corner || next.isEmpty() ? QStringLiteral("The next one starts %1.").arg(when) : next.first().name;
        small = QStringLiteral("It starts %1.").arg(when);
        first = q("Play Now");
        second = q("Stay Here");
    } else if (over) {
        if (!next.isEmpty()) second = q("Play the Next One");
        first = q("Play Again");
    } else if (step == Player::Opening || (playing && m_p.engine() && m_p.engine()->waiting() && !m_p.paused())) {
        words = step != Player::Opening ? q("Waiting for the server…") : m_p.words().isEmpty() ? q("Opening…") : m_p.words();
    }
    if (m_shape == Corner) small.clear();
    m_words->setText(words);
    m_words->setVisible(!words.isEmpty());
    m_small->setText(small);
    m_small->setVisible(!small.isEmpty());
    m_bar->setVisible(step == Player::Fetching);
    m_bar->setRange(0, m_p.share() < 0 ? 0 : 1000);
    if (m_p.share() >= 0) m_bar->setValue(int(m_p.share() * 1000));
    m_first->setText(first);
    m_first->setVisible(!first.isEmpty());
    m_second->setText(second);
    m_second->setVisible(!second.isEmpty());
    if (const bool says = !words.isEmpty() || !first.isEmpty() || !second.isEmpty(); says == m_middle->isHidden()) {
        m_middle->setVisible(says);
        m_chrome->update();
    }
    if (m_shape == Corner && !m_middle->isHidden())           // (the small one has no room for both)
        for (const char* id : {"play", "rewind", "skip"}) button(q(id))->setVisible(false);
    else if (m_shape == Corner)
        for (const char* id : {"play", "rewind", "skip"}) button(q(id))->setVisible(true);
    putMiddle();
    showTime();
    if (rests()) {
        if (!m_rest.isActive() && m_fade > 0) m_rest.start();
    } else {
        fadeTo(1);
    }
}

void PlayerBox::showTime()
{
    const double at = m_p.at(), length = m_p.length();
    const QString text = length > 0 ? QStringLiteral("%1 / %2").arg(clock(at), clock(length)) : m_p.film() ? clock(at) : QString();
    if (m_time->text() != text) m_time->setText(text);
    if (!m_seek->isHeld()) m_seek->setShare(length > 0 ? at / length : 0);
    m_seek->setAhead(length > 0 && m_p.engine() ? m_p.engine()->loadedTo() / length : 0);
}

void PlayerBox::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
}

// ---------------------------------------------------------------------------------------------------------------
// The controls come and go

bool PlayerBox::rests() const { return m_p.step() == Player::Playing && !m_p.paused() && !m_menu && !m_seek->isHeld() && !m_volume->isHeld(); }

void PlayerBox::fadeTo(double to)
{
    m_there = to > 0;
    makeRoom();
    if (m_fading.state() == QAbstractAnimation::Running ? m_fading.endValue().toDouble() == to : m_fade == to) return;
    m_fading.stop();
    m_fading.setStartValue(m_fade);
    m_fading.setEndValue(to);
    m_fading.start();
}

// The subtitles stand above the controls while those are there.
void PlayerBox::makeRoom()
{
    if (m_p.engine()) m_p.engine()->setSubtitleRoom(m_there && height() > 0 ? (m_shape == Corner ? 54.0 : m_shape == Full ? 92.0 : 78.0) / height() : 0);
}

void PlayerBox::wake()
{
    fadeTo(1);
    m_rest.start();
}

void PlayerBox::enterEvent(QEnterEvent*) { wake(); }

void PlayerBox::leaveEvent(QEvent*)
{
    if (rests() && m_shape != Full) fadeTo(0);
}

bool PlayerBox::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseMove || e->type() == QEvent::Enter) wake();
    if (e->type() == QEvent::Wheel && o != m_volume) {
        wheelEvent(static_cast<QWheelEvent*>(e));
        return true;
    }
    return QWidget::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------
// Pointer and keys

void PlayerBox::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    setFocus();
    m_pressed = e->globalPosition().toPoint();
    m_was = geometry();
    m_moved = false;
    const QPoint at = e->position().toPoint();
    m_edge = m_shape == Corner ? (at.x() < 7 ? 1 : 0) | (at.y() < 7 ? 2 : 0) : 0;
}

void PlayerBox::mouseMoveEvent(QMouseEvent* e)
{
    wake();
    if (m_shape != Corner) return;
    const QPoint at = e->position().toPoint();
    if (!(e->buttons() & Qt::LeftButton)) {
        const int edge = (at.x() < 7 ? 1 : 0) | (at.y() < 7 ? 2 : 0);
        setCursor(edge == 3 ? Qt::SizeFDiagCursor : edge == 1 ? Qt::SizeHorCursor : edge == 2 ? Qt::SizeVerCursor : Qt::PointingHandCursor);
        return;
    }
    const QPoint by = e->globalPosition().toPoint() - m_pressed;
    if (!m_moved && by.manhattanLength() < QApplication::startDragDistance()) return;
    m_moved = true;
    const QWidget* in = parentWidget();
    QRect r = m_was;
    if (m_edge) {                                             // wider or narrower; its lower right corner stays
        const int most = qMin(qMin(r.right() + 1, (r.bottom() + 1) * 16 / 9), in->width() / 2);
        const int wide = qBound(qMin(240, most), m_was.width() - (m_edge & 1 ? by.x() : by.y() * 16 / 9), most);
        r = QRect(m_was.right() + 1 - wide, m_was.bottom() + 1 - wide * 9 / 16, wide, wide * 9 / 16);
    } else {
        r.translate(by);
        r.moveLeft(qBound(0, r.left(), qMax(0, in->width() - r.width())));
        r.moveTop(qBound(0, r.top(), qMax(0, in->height() - r.height())));
    }
    setGeometry(r);
}

void PlayerBox::keepPlace()
{
    const QWidget* in = parentWidget();
    m_p.settings().playerCorner = QStringLiteral("%1,%2,%3").arg(in->width() - x() - width()).arg(in->height() - y() - height()).arg(width());
    m_p.keepSettings();
}

void PlayerBox::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    if (m_shape == Corner) {
        if (!m_moved) return m_p.goBack();
        keepPlace();
        return;
    }
    if (std::exchange(m_toggled, false)) return;              // the second click of a double-click
    m_paused.reset();
    if (rect().contains(e->position().toPoint()) && m_p.step() == Player::Playing) {
        m_paused = m_p.paused();
        m_p.toggle();
    }
}

void PlayerBox::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || m_shape == Corner) return;
    m_toggled = true;
    // The first click paused it (or let it go on): as it was before. (Not another toggle: the player hears of the first one
    // only a moment later.)
    if (m_p.step() == Player::Playing && m_paused) m_p.setPaused(*m_paused);
    m_p.setFull(!m_p.isFull());
}

void PlayerBox::wheelEvent(QWheelEvent* e)
{
    // In a card the wheel scrolls the page, as everywhere; on the whole screen it is the volume.
    if (m_shape != Full && !m_volume->underMouse()) return e->ignore();
    wake();
    m_p.setVolume(qBound(0, m_p.settings().playerVolume + (e->angleDelta().y() > 0 ? 5 : -5), 100));
    e->accept();
}

void PlayerBox::keyPressEvent(QKeyEvent* e)
{
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return QWidget::keyPressEvent(e);
    switch (e->key()) {
    case Qt::Key_Space:
    case Qt::Key_K:
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaTogglePlayPause: m_p.toggle(); break;
    case Qt::Key_Left:
    case Qt::Key_J: m_p.skip(-10); break;
    case Qt::Key_Right:
    case Qt::Key_L: m_p.skip(30); break;
    case Qt::Key_Up: m_p.setVolume(qMin(100, m_p.settings().playerVolume + 5)); break;
    case Qt::Key_Down: m_p.setVolume(qMin(100, m_p.settings().playerVolume) - 5); break;
    case Qt::Key_Home: m_p.seek(0); break;
    case Qt::Key_M: m_p.setMuted(!m_p.settings().playerMuted); break;
    case Qt::Key_F:
        if (m_shape != Corner) m_p.setFull(!m_p.isFull());
        break;
    case Qt::Key_Escape:
        if (!m_p.isFull()) return QWidget::keyPressEvent(e);
        m_p.setFull(false);
        break;
    default: return QWidget::keyPressEvent(e);
    }
    wake();
    e->accept();
}

// ---------------------------------------------------------------------------------------------------------------
// Its menus

void PlayerBox::popup(QAbstractButton* from, const std::function<void(QMenu*)>& fill)
{
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->setToolTipsVisible(true);
    fill(m);
    m_menu = true;
    static_cast<OverButton*>(from)->update();
    connect(m, &QMenu::aboutToHide, this, [this] {
        m_menu = false;
        wake();
    });
    const QSize size = m->sizeHint();
    m->popup(from->mapToGlobal(QPoint(from->width() - size.width(), -size.height() - 6)));
}

namespace {
void choices(QMenu* m, const QList<Player::Choice>& l, const std::function<void(const QString&)>& chosen)
{
    auto* g = new QActionGroup(m);
    for (const Player::Choice& c : l) {
        QAction* a = m->addAction(QString(c.name).replace(QLatin1Char('&'), QLatin1String("&&")), m, [chosen, key = c.key] { chosen(key); });
        a->setCheckable(true);
        a->setChecked(c.chosen);
        a->setEnabled(c.whyNot.isEmpty());
        a->setToolTip(c.whyNot);
        g->addAction(a);
    }
}
}  // namespace

void PlayerBox::fillCaptions(QMenu* m)
{
    choices(m, m_p.subtitles(), [this](const QString& key) { m_p.setSubtitle(key); });
    m->addSeparator();
    const int now = m_p.settings().playerTextSize;
    QList<Player::Choice> sizes;
    QString name = q("Medium");
    for (const auto& [percent, text] : {std::pair{75, "Small"}, {100, "Medium"}, {130, "Large"}, {170, "Very Large"}}) {
        sizes << Player::Choice{QString::number(percent), q(text), {}, percent == now};
        if (percent == now) name = q(text);
    }
    QMenu* size = m->addMenu(q("Text Size"));
    choices(size, sizes, [this](const QString& key) { m_p.setTextSize(key.toInt()); });
    const double delay = m_p.engine() ? m_p.engine()->subtitleDelay() : 0;
    QMenu* timing = m->addMenu(q("Timing"));
    const auto later = [this, timing, delay](const char* text, double by) {
        timing->addAction(q(text), timing, [this, by, delay] { if (m_p.engine()) m_p.engine()->setSubtitleDelay(by == 0 ? 0 : delay + by); });
    };
    later("Half a Second Earlier", -0.5);
    later("Half a Second Later", 0.5);
    timing->addSeparator();
    later(qAbs(delay) < 0.01 ? "As in the File" : qPrintable(QStringLiteral("As in the File (now %1%2 s)").arg(delay > 0 ? q("+") : q("−")).arg(qAbs(delay), 0, 'f', 1)), 0);
    size->setEnabled(m_p.engine());
    timing->setEnabled(m_p.engine());
}

void PlayerBox::fillSounds(QMenu* m)
{
    const QList<Player::Choice> l = m_p.sounds();
    if (l.isEmpty()) m->addAction(q("It Has No Sound"))->setEnabled(false);
    choices(m, l, [this](const QString& key) { m_p.setSound(key); });
}

void PlayerBox::fillSettings(QMenu* m)
{
    const QList<Player::Choice> l = m_p.qualities();
    if (l.size() > 1) choices(m->addMenu(q("Quality")), l, [this](const QString& key) { m_p.setQuality(key); });
    choices(m->addMenu(q("Speed")), Player::speeds(m_p.engine() ? m_p.engine()->speed() : 1), [this](const QString& key) { m_p.setSpeed(key); });
    m->addSeparator();
    m->addAction(q("Close the Film"), m, [this] { m_p.close(); });
}

void PlayerBox::contextMenuEvent(QContextMenuEvent* e)
{
    if (!m_p.film()) return;
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->setToolTipsVisible(true);
    if (m_shape == Corner) {
        m->addAction(q("Back to the Film"), m, [this] { m_p.goBack(); });
        m->addAction(q("Close the Film"), m, [this] { m_p.close(); });
    } else {
        fillCaptions(m->addMenu(q("Subtitles")));
        fillSounds(m->addMenu(q("Sound")));
        fillSettings(m);
    }
    m_menu = true;
    connect(m, &QMenu::aboutToHide, this, [this] {
        m_menu = false;
        wake();
    });
    m->popup(e->globalPos());
}
