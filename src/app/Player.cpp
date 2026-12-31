#include "Player.h"

#include "AppData.h"
#include "PlayerBox.h"
#include "PlayerCards.h"
#include "core/Format.h"
#include "core/Jellyfin.h"

#include <QCloseEvent>
#include <QDir>
#include <QEventLoop>
#include <QGuiApplication>
#include <QScreen>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
QString q(const char* s) { return QString::fromUtf8(s); }
constexpr int kNextIn = 10;                                   // seconds
constexpr int kTries = 5;                                     // half a minute altogether, for a server that starts again
int g_tryAgain = 2000;
}  // namespace

Player::Player(Settings& s, QWidget* window) : QObject(window), m_s(s), m_window(window)
{
    m_library = new PlayerLibrary(QDir(appdata::folder()).filePath(q("tools")), this);
    m_box = new PlayerBox(*this);
    m_box->hide();
    connect(m_library, &PlayerLibrary::progress, this, [this](qint64 got, qint64 of) {
        if (m_step != Fetching) return;
        m_share = of > 0 && got < of ? double(got) / double(of) : -1;
        m_words = got >= of && of > 0 ? q("Unpacking the player…") : QStringLiteral("Getting the player, %1").arg(of > 0 ? QStringLiteral("%1 of %2").arg(core::fmt::size(got), core::fmt::size(of)) : core::fmt::size(got));
        emit changed();
    });
    connect(m_library, &PlayerLibrary::done, this, [this](bool ok, const QString& why) {
        if (m_step != Fetching) return;
        if (ok) return begin();
        if (why.isEmpty()) return close();                    // stopped by the user
        setStep(Failed, why);
    });
    m_place.setSingleShot(true);
    m_place.setInterval(0);
    connect(&m_place, &QTimer::timeout, this, &Player::place);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &Player::begin);
    m_second.setInterval(1000);
    connect(&m_second, &QTimer::timeout, this, &Player::second);
    if (window) window->installEventFilter(this);
}

Player::~Player()
{
    delete m_box;
    delete m_full;
    delete m_engine;
}

// ---------------------------------------------------------------------------------------------------------------
// A film from its beginning to its end

bool Player::wake()
{
    if (m_engine) return true;
    if (!VideoEngine::isLoaded()) return false;
    m_engine = new VideoEngine(this);
    m_engine->setVolume(m_s.playerVolume);
    m_engine->setMuted(m_s.playerMuted);
    m_engine->setSubtitleSize(m_s.playerTextSize / 100.0);
    connect(m_engine, &VideoEngine::moved, this, &Player::moved);
    connect(m_engine, &VideoEngine::changed, this, [this] {
        if (m_step == Over && !m_engine->atEnd()) {           // gone back into it
            m_countdown = 0;
            setStep(Playing);
        }
        if (m_film && m_step == Playing && m_engine->paused() != std::exchange(m_wasPaused, m_engine->paused())) m_film->report(*m_engine, true);
        keepAwake();
        emit changed();
    });
    connect(m_engine, &VideoEngine::opened, this, [this] {
        if (!m_film || m_step != Opening) return;
        m_wasPaused = m_engine->paused();
        m_tries = 0;
        setStep(Playing);
        m_film->opened(*m_engine);
    });
    connect(m_engine, &VideoEngine::ended, this, &Player::ended);
    m_box->engineCame();
    return true;
}

void Player::open(FilmSource* film, double at)
{
    if (!film) return;
    if (m_film) letGo(this->at(), false);
    m_film = film;
    film->setParent(this);
    m_wanted = at;
    m_countdown = 0;
    m_startPaused = m_wantCorner = false;
    connect(film, &FilmSource::ready, this, [this, film](const VideoEngine::Film& f) {
        if (film != m_film || !wake()) return;
        VideoEngine::Film now = f;
        now.paused = std::exchange(m_startPaused, false);
        if (film->page() != QLatin1String("jellyfin")) now.subtitle = m_s.playerSubtitles;   // (Jellyfin has its own rules for them)
        m_engine->open(now);
    });
    connect(film, &FilmSource::failed, this, [this, film](const QString& why) {
        if (film == m_film) failed(why);
    });
    connect(film, &FilmSource::changed, this, [this, film] {
        if (film == m_film) emit changed();
    });
    emit filmChanged();
    begin();
    m_second.start();
    placeSoon();
}

bool Player::goOn(const QString& page, const QString& id)
{
    if (!m_film || m_film->page() != page || m_film->id() != id || m_step == Over || m_step == Failed) return false;
    if (m_step == Playing && paused()) toggle();
    goBack();
    return true;
}

void Player::begin()
{
    if (!m_film) return;
    m_other = false;
    QString why;
    if (!m_library->ready(&why)) {
        if (!why.isEmpty() || !PlayerLibrary::canFetch()) return setStep(Failed, why);
        m_share = -1;
        setStep(Fetching, q("Getting the player…"));
        m_library->fetch();
        return;
    }
    if (m_engine && m_engine->isOpen()) m_engine->stop();
    setStep(Opening, m_tries > 0 ? m_words : QString());
    m_film->begin(m_wanted);
}

void Player::letGo(double at, bool finished)
{
    if (!m_film) return;
    FilmSource* f = m_film;
    m_film = nullptr;
    disconnect(f, nullptr, this, nullptr);
    m_retry.stop();
    m_tries = 0;
    m_brokeAt = -1;
    f->over(at, finished || m_step == Over);
    if (m_engine && m_engine->isOpen()) m_engine->stop();
    // It goes once Jellyfin has what it was told last.
    f->setParent(nullptr);
    auto* wait = new QTimer(f);
    connect(wait, &QTimer::timeout, f, [f, left = 40]() mutable {
        if (--left <= 0 || f->openRequests() == 0) f->deleteLater();
    });
    wait->start(250);
}

void Player::close()
{
    if (!m_film) return;
    const double last = at();
    letGo(last, false);
    if (m_library->busy()) m_library->stop();                 // (another film in its place still needs it)
    m_second.stop();
    m_countdown = 0;
    m_wantCorner = false;
    if (isFull()) setFull(false);
    setStep(Nothing);
    emit filmChanged();
    placeSoon();
}

void Player::setStep(Step s, const QString& words)
{
    if (!m_box) return;
    m_step = s;
    m_words = words;
    keepAwake();
    emit changed();
    emit moved();
    if ((s == Nothing) != !m_box->isVisible()) placeSoon();
}

void Player::ended(VideoEngine::End how, const QString& why)
{
    if (!m_film || how == VideoEngine::End::Stopped) return;
    if (how == VideoEngine::End::Broke) {
        // The line broke, or the server starts again: it goes on by itself where it was. Twice at the same place it's the file.
        const double was = std::exchange(m_brokeAt, m_engine->at());
        m_wanted = m_brokeAt;
        m_startPaused = m_engine->held();
        m_film->over(m_wanted, false);
        if (was >= 0 && qAbs(was - m_brokeAt) < 2) return setStep(Failed, why);
        m_tries = 1;
        return failed(why);
    }
    if (how == VideoEngine::End::Failed) {
        m_wanted = m_engine->at();                            // Try Again goes on there
        m_film->over(m_wanted, false);
        return failed(why);
    }
    m_film->over(length(), true);
    if (m_film->goesOn() && m_film->isSound()) return next();
    m_countdown = m_film->goesOn() ? kNextIn : 0;
    setStep(Over);
    if (!m_countdown && isFull()) setFull(false);
    if (!m_countdown && m_corner) close();                    // over, in the corner: nothing to look at
}

void Player::failed(const QString& why)
{
    if (m_tries == 0 || m_tries > kTries) {
        m_tries = 0;
        return setStep(Failed, why);
    }
    m_retry.start(g_tryAgain * m_tries++);
    setStep(Opening, q("The connection broke. Packrat tries again…"));
}

void Player::setTryAgainMs(int ms) { g_tryAgain = ms; }

void Player::second()
{
    if (!m_film) return;
    if (m_step == Playing && m_engine) m_film->report(*m_engine, false);
    if (m_step == Over && m_countdown > 0) {
        if (--m_countdown == 0) next();
        else emit changed();
    }
}

void Player::stay()
{
    m_countdown = 0;
    emit changed();
    if (isFull()) setFull(false);
}

void Player::again()
{
    if (!m_film) return;
    if (m_step == Over) {
        m_countdown = 0;
        m_wanted = 0;
    }
    m_brokeAt = -1;
    begin();
}

void Player::next(const QString& id)
{
    if (!m_film) return;
    const QList<FilmSource::Next> l = m_film->next();
    if (l.isEmpty()) return;
    if (m_step == Playing || m_step == Opening) m_film->over(at(), false);
    if (!m_film->go(id.isEmpty() ? l.first().id : id)) return;
    m_countdown = 0;
    m_wanted = -1;
    emit filmChanged();
    begin();
}

void Player::quit()
{
    if (!m_film) return;
    const QPointer<FilmSource> f = m_film;
    close();
    // At most a second and a half, for the last words to a Jellyfin.
    QEventLoop loop;
    QTimer look;
    connect(&look, &QTimer::timeout, &loop, [&loop, f, left = 30]() mutable {
        if (!f || f->openRequests() == 0 || --left <= 0) loop.quit();
    });
    if (!f || f->openRequests() == 0) return;
    look.start(50);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

// ---------------------------------------------------------------------------------------------------------------
// While it plays

double Player::length() const { return m_engine && m_film ? m_engine->length() : 0; }
double Player::at() const
{
    if (m_step == Over && length() > 0) return length();      // (its last picture begins a little earlier)
    return m_engine && m_engine->isOpen() ? m_engine->at() : qMax(0.0, m_wanted);
}
bool Player::paused() const { return !m_engine || m_engine->paused(); }

void Player::toggle()
{
    if (m_step == Over || m_step == Failed) return again();
    if (m_engine && m_step == Playing) m_engine->setPaused(!m_engine->paused());
}

void Player::setPaused(bool on)
{
    if (m_engine && m_step == Playing) m_engine->setPaused(on);
}

void Player::skip(double seconds)
{
    if (m_step == Playing || (m_step == Over && seconds < 0)) seek(at() + seconds);
}

void Player::seek(double at, bool exact)
{
    if (!m_engine || (m_step != Playing && m_step != Over)) return;
    if (m_other) {
        m_countdown = 0;
        m_wanted = at;
        return begin();
    }
    m_engine->seek(at, exact);
    if (exact && m_film && m_step == Playing) m_film->report(*m_engine, true);
}

void Player::goTo(double at)
{
    if (!m_film) return;
    if (m_step == Failed) {
        m_wanted = at;
        return again();
    }
    if (m_step == Opening && m_retry.isActive()) m_wanted = at;   // the next try begins there
    else seek(at);
}

QString Player::nameOf(const VideoEngine::Track& t, bool sound)
{
    core::jelly::Item one;
    core::jelly::Stream s;
    s.type = sound ? q("Audio") : q("Subtitle");
    s.language = t.language.toLower();
    s.codec = t.codec;
    s.channels = t.channels;
    s.forced = t.forced;
    s.title = t.title;
    one.streams << s;
    const QString text = sound ? core::jelly::soundText(one) : core::jelly::language(s.language);
    if (!t.title.isEmpty() && t.title != text) return t.language.isEmpty() && !sound ? t.title : QStringLiteral("%1 (%2)").arg(text, t.title);
    return t.forced && !sound ? QStringLiteral("%1 (Forced)").arg(text) : text;
}

namespace {
// Two of the same name are told apart by their numbers.
QList<Player::Choice> numbered(QList<Player::Choice> l)
{
    for (int i = 0; i < l.size(); ++i) {
        int same = 1;
        for (int k = i + 1; k < l.size(); ++k)
            if (l.at(k).name == l.at(i).name) l[k].name += QStringLiteral(" %1").arg(++same);
    }
    return l;
}
}  // namespace

QList<Player::Choice> Player::sounds() const
{
    QList<Choice> l;
    if (!m_film) return l;
    if (m_film->hasOwnTracks()) {
        for (const FilmSource::Track& t : m_film->sounds()) l << Choice{QStringLiteral("s%1").arg(t.id), t.name, t.whyNot, t.chosen};
    } else if (m_engine) {
        for (const VideoEngine::Track& t : m_engine->sounds()) l << Choice{QStringLiteral("e%1").arg(t.id), nameOf(t, true), {}, t.chosen};
    }
    return numbered(l);
}

QList<Player::Choice> Player::subtitles() const
{
    QList<Choice> l;
    const QList<FilmSource::Track> more = m_film ? m_film->subtitles() : QList<FilmSource::Track>();
    if (m_engine && m_film && !m_film->hasOwnTracks())
        for (const VideoEngine::Track& t : m_engine->subtitles())
            if (!t.external || more.isEmpty()) l << Choice{QStringLiteral("e%1").arg(t.id), nameOf(t, false), {}, t.chosen};
    for (const FilmSource::Track& t : more) l << Choice{QStringLiteral("s%1").arg(t.id), t.name, t.whyNot, t.chosen};
    l = numbered(l);
    const bool any = std::any_of(l.cbegin(), l.cend(), [](const Choice& c) { return c.chosen; });
    l.prepend({q("off"), q("Off"), {}, !any});
    return l;
}

QList<Player::Choice> Player::qualities() const
{
    QList<Choice> l;
    if (m_film)
        for (const FilmSource::Quality& one : m_film->qualities()) l << Choice{one.id, one.name, {}, one.id == m_film->quality()};
    return l;
}

QList<Player::Choice> Player::speeds(double now)
{
    QList<Choice> l;
    for (const double s : {0.5, 0.75, 1.0, 1.25, 1.5, 2.0}) l << Choice{QString::number(s), s == 1.0 ? q("Normal") : QStringLiteral("%1×").arg(s), {}, qAbs(s - now) < 0.01};
    return l;
}

QList<VideoEngine::Chapter> Player::chapters() const
{
    if (m_engine && !m_engine->chapters().isEmpty()) return m_engine->chapters();
    return m_film ? m_film->chapters() : QList<VideoEngine::Chapter>();
}

int Player::chapterAt(double at) const
{
    const QList<VideoEngine::Chapter> all = chapters();
    int now = -1;
    for (int i = 0; i < all.size(); ++i)
        if (all.at(i).at <= at + 0.05) now = i;
    return now;
}

void Player::setSound(const QString& key)
{
    if (!m_film || !m_engine) return;
    const int id = key.mid(1).toInt();
    if (key.startsWith(QLatin1Char('s'))) {
        if (m_film->setSound(id)) anew();
        return;
    }
    m_engine->setSound(id);
    for (const VideoEngine::Track& t : m_engine->sounds())
        if (t.id == id) m_film->soundChosen(t.index);
}

void Player::setSubtitle(const QString& key)
{
    if (!m_film || !m_engine) return;
    const bool file = m_film->page() != QLatin1String("jellyfin");
    const int id = key.mid(1).toInt();
    if (key == QLatin1String("off")) {
        m_engine->setSubtitle(0);
        m_film->subtitleChosen(-1);
        if (file) m_s.playerSubtitles = q("no");
    } else if (key.startsWith(QLatin1Char('s'))) {
        m_film->setSubtitle(*m_engine, id);
    } else {
        m_engine->setSubtitle(id);
        for (const VideoEngine::Track& t : m_engine->subtitles()) {
            if (t.id != id) continue;
            m_film->subtitleChosen(t.index);
            if (file) m_s.playerSubtitles = t.language;
        }
    }
    if (file) keepSettings();
    emit changed();
}

void Player::setQuality(const QString& key)
{
    if (!m_film || !m_engine || m_film->quality() == key) return;
    m_film->setQuality(key);
    anew();
}

// The server has to send it in another way: from where it is now. At its end that waits until it's played again.
void Player::anew()
{
    if (m_step == Over) {
        m_other = true;
        emit changed();
        return;
    }
    if (m_step == Failed) return again();
    if (m_step == Playing) m_startPaused = m_engine->held();
    m_wanted = at();
    m_film->over(m_wanted, false);
    begin();
}

void Player::setSpeed(const QString& key)
{
    if (m_engine) m_engine->setSpeed(key.toDouble());
}

void Player::setVolume(int percent)
{
    m_s.playerVolume = qBound(0, percent, 130);
    m_s.playerMuted = false;
    if (m_engine) {
        m_engine->setVolume(m_s.playerVolume);
        m_engine->setMuted(false);
    }
    keepSettings();
}

void Player::setMuted(bool on)
{
    m_s.playerMuted = on;
    if (m_engine) m_engine->setMuted(on);
    keepSettings();
}

void Player::setTextSize(int percent)
{
    m_s.playerTextSize = percent;
    if (m_engine) m_engine->setSubtitleSize(percent / 100.0);
    keepSettings();
}

// The screen stays on while a film plays. (Music alone doesn't keep it on.)
void Player::keepAwake()
{
    const bool on = m_step == Playing && m_engine && !m_engine->paused() && m_film && !m_film->isSound();
    if (on == m_awake) return;
    m_awake = on;
#ifdef Q_OS_WIN
    SetThreadExecutionState(on ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// Where it is seen

void Player::addSlot(PlayerSlot* slot) { m_slots << slot; }

void Player::place()
{
    if (!m_box || m_full) return;
    m_slots.removeAll(nullptr);
    PlayerSlot* in = nullptr;
    for (PlayerSlot* s : std::as_const(m_slots))
        if (s->isVisible() && (!m_film || s->page() == m_film->page() || (s->page().isEmpty() && m_film->page() != QLatin1String("jellyfin")))) in = s;
    const bool keys = std::exchange(m_wantKeys, false) || m_box->hasFocus();
    if (in && !(m_wantCorner && m_film)) {
        m_corner = false;
        if (m_box->parentWidget() != in) m_box->setParent(in);
        m_box->setGeometry(in->rect());
        m_box->setShape(PlayerBox::Card);
        m_box->show();
        if (keys && m_film) m_box->setFocus();
        emit changed();
        return;
    }
    if (!m_film || !m_window || (!m_corner && ((m_step == Over && !m_countdown) || m_step == Failed))) {
        const bool over = m_film;
        m_corner = false;
        rest();
        if (over) close();
        return;
    }
    QWidget* const in2 = root();
    m_corner = true;
    if (m_box->parentWidget() != in2) m_box->setParent(in2);
    m_box->setGeometry(cornerRect());
    m_box->setShape(PlayerBox::Corner);
    m_box->show();
    m_box->raise();
    if (keys && m_wantCorner) m_box->setFocus();              // (made small by its button: the keys still are the film's)
    emit changed();
}

QWidget* Player::root() const
{
    if (!m_window) return nullptr;
    auto* w = m_window->property("playerRoot").value<QWidget*>();
    return w ? w : m_window.data();
}

// Hidden it stays with the window: a page can go for good (after signing out).
void Player::rest()
{
    if (!m_box) return;
    m_box->hide();
    if (QWidget* w = root(); m_box->parentWidget() != w) m_box->setParent(w);
}

QRect Player::cornerRect() const
{
    const QWidget* root = m_box->parentWidget();
    const QStringList kept = m_s.playerCorner.split(QLatin1Char(','));
    const int wide = qBound(240, kept.size() == 3 ? kept.at(2).toInt() : 320, qMax(240, root->width() / 2));
    const QSize size(wide, wide * 9 / 16);
    const int right = kept.size() == 3 ? kept.at(0).toInt() : 16, bottom = kept.size() == 3 ? kept.at(1).toInt() : 60;
    return QRect(QPoint(qBound(0, root->width() - right - size.width(), qMax(0, root->width() - size.width())),
                        qBound(0, root->height() - bottom - size.height(), qMax(0, root->height() - size.height()))),
                 size);
}

void Player::toCorner()
{
    if (!m_film) return;
    if (isFull()) setFull(false);
    m_wantCorner = m_wantKeys = true;
    placeSoon();
}

void Player::goBack()
{
    m_wantCorner = false;
    m_wantKeys = true;
    if (m_film) emit backWanted(m_film->page());
    placeSoon();
}

void Player::setFull(bool on)
{
    if (on == isFull() || !m_box) return;
    if (!on) {
        QWidget* w = m_full;
        m_full = nullptr;
        m_box->setParent(m_window);
        m_box->hide();
        w->removeEventFilter(this);
        w->close();
        w->deleteLater();
        place();
        if (m_window) m_window->activateWindow();
        m_box->setFocus();
        return;
    }
    if (!m_film) return;
    auto* w = new QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint);
    w->setObjectName(q("playerWindow"));
    w->setWindowTitle(m_film->title());
    w->setAttribute(Qt::WA_OpaquePaintEvent);
    if (m_window) {
        w->setWindowIcon(m_window->windowIcon());
        if (QScreen* s = m_window->screen()) w->setGeometry(s->geometry());
    }
    w->installEventFilter(this);
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(m_box);
    m_full = w;
    m_corner = false;
    m_box->setShape(PlayerBox::Full);
    m_box->show();
    w->showFullScreen();
    w->activateWindow();
    m_box->setFocus();
    emit changed();
}

bool Player::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_full && e->type() == QEvent::Close) {          // Alt+F4 on the whole screen: only that ends
        e->ignore();
        QTimer::singleShot(0, this, [this] { setFull(false); });
        return true;
    }
    if (o == m_window && e->type() == QEvent::Resize && m_corner) placeSoon();
    return QObject::eventFilter(o, e);
}
