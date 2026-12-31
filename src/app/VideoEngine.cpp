#include "VideoEngine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QMutex>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QThread>
#include <QWaitCondition>

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <atomic>
#include <clocale>
#include <cstring>

// ---------------------------------------------------------------------------------------------------------------
// The library's functions, found by name

#define MPV_FUNCTIONS(X) \
    X(mpv_client_api_version) X(mpv_create) X(mpv_initialize) X(mpv_terminate_destroy) X(mpv_set_option_string) X(mpv_command_async) \
    X(mpv_set_property_async) X(mpv_get_property_string) X(mpv_observe_property) X(mpv_free) X(mpv_error_string) X(mpv_wait_event) \
    X(mpv_set_wakeup_callback) X(mpv_render_context_create) X(mpv_render_context_free) X(mpv_render_context_render) \
    X(mpv_render_context_update) X(mpv_render_context_set_update_callback) X(mpv_stream_cb_add_ro)

namespace {

struct Library {
#define DECLARE(name) decltype(&::name) name = nullptr;
    MPV_FUNCTIONS(DECLARE)
#undef DECLARE
    bool loaded = false;
};
Library g_lib;
bool g_silent = false;

bool resolve(QLibrary& file)
{
    Library l;
#define FIND(name) \
    l.name = reinterpret_cast<decltype(l.name)>(file.resolve(#name)); \
    if (!l.name) return false;
    MPV_FUNCTIONS(FIND)
#undef FIND
    if ((l.mpv_client_api_version() >> 16) != (MPV_CLIENT_API_VERSION >> 16)) return false;
    l.loaded = true;
    g_lib = l;
    return true;
}

QString textOf(mpv_handle* h, const char* name)
{
    char* s = g_lib.mpv_get_property_string(h, name);
    const QString r = QString::fromUtf8(s ? s : "");
    if (s) g_lib.mpv_free(s);
    return r;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Drawing: a thread with a graphics context of its own. Without one (a remote desktop, tests) the processor draws.

class VideoPainter : public QThread {
public:
    VideoPainter(VideoEngine* engine, mpv_handle* h) : m_engine(engine), m_mpv(h)
    {
        setObjectName(QStringLiteral("video"));
        if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
        m_surface = std::make_unique<QOffscreenSurface>();    // (has to be made on the main thread)
        m_surface->create();
        if (!m_surface->isValid()) m_surface.reset();
    }

    ~VideoPainter() override
    {
        {
            const QMutexLocker hold(&m_mutex);
            m_quit = true;
        }
        m_wake.wakeAll();
        wait();
    }

    // The library needs somebody to draw before a film is opened, or it plays sound only.
    void waitUntilReady()
    {
        QMutexLocker hold(&m_mutex);
        while (!m_ready) m_wake.wait(&m_mutex, 5000);
    }

    void setSize(const QSize& s)
    {
        {
            const QMutexLocker hold(&m_mutex);
            if (m_size == s) return;
            m_size = s;
            m_redraw = true;
        }
        m_wake.wakeAll();
    }

    QImage picture() const
    {
        const QMutexLocker hold(&m_mutex);
        return m_front;
    }

    void clear()
    {
        const QMutexLocker hold(&m_mutex);
        m_front = QImage();
    }

    bool usesGraphicsCard() const { return m_gl; }

protected:
    void run() override
    {
        std::unique_ptr<QOpenGLContext> context;
        if (m_surface) {
            context = std::make_unique<QOpenGLContext>();
            QSurfaceFormat f;
            f.setVersion(3, 3);
            f.setProfile(QSurfaceFormat::CoreProfile);
            context->setFormat(f);
            if (!context->create() || !context->makeCurrent(m_surface.get())) context.reset();
        }
        mpv_render_context* r = nullptr;
        if (context) {
            mpv_opengl_init_params gl{[](void* c, const char* name) -> void* { return reinterpret_cast<void*>(static_cast<QOpenGLContext*>(c)->getProcAddress(name)); }, context.get()};
            mpv_render_param p[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)}, {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl}, {MPV_RENDER_PARAM_INVALID, nullptr}};
            if (g_lib.mpv_render_context_create(&r, m_mpv, p) < 0) r = nullptr;
            m_gl = r != nullptr;
        }
        if (!r) {
            mpv_render_param p[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)}, {MPV_RENDER_PARAM_INVALID, nullptr}};
            if (g_lib.mpv_render_context_create(&r, m_mpv, p) < 0) r = nullptr;
        }
        if (r) g_lib.mpv_render_context_set_update_callback(r, [](void* self) { static_cast<VideoPainter*>(self)->wakeUp(); }, this);
        {
            const QMutexLocker hold(&m_mutex);
            m_ready = true;
        }
        m_wake.wakeAll();

        while (r) {
            QSize size;
            bool redraw = false;
            {
                QMutexLocker hold(&m_mutex);
                while (!m_quit && !m_news && !m_redraw) m_wake.wait(&m_mutex);
                if (m_quit) break;
                size = m_size;
                redraw = std::exchange(m_redraw, false);
                m_news = false;
            }
            const bool fresh = g_lib.mpv_render_context_update(r) & MPV_RENDER_UPDATE_FRAME;
            if ((!fresh && !redraw) || size.isEmpty()) continue;
            QImage out = blank(size);
            if (m_gl ? drawWithCard(r, context.get(), &out) : drawWithProcessor(r, &out)) {
                {
                    const QMutexLocker hold(&m_mutex);
                    m_front = out;
                }
                if (!m_told.exchange(true)) {                 // (one at a time: a busy window isn't buried in them)
                    QMetaObject::invokeMethod(m_engine, [this] {
                        m_told = false;
                        emit m_engine->pictureChanged();
                    }, Qt::QueuedConnection);
                }
            }
        }
        if (r) g_lib.mpv_render_context_free(r);
        if (context) {
            if (m_target) context->functions()->glDeleteFramebuffers(1, &m_target);
            if (m_texture) context->functions()->glDeleteTextures(1, &m_texture);
            context->doneCurrent();
        }
    }

private:
    void wakeUp()
    {
        {
            const QMutexLocker hold(&m_mutex);
            m_news = true;
        }
        m_wake.wakeAll();
    }

    // One of a few pictures used in turn: one that nobody paints any more.
    QImage blank(const QSize& size)
    {
        for (QImage& i : m_pool) {
            if (i.size() != size) i = QImage(size, QImage::Format_RGB32);
            else if (!i.isDetached()) continue;
            return i;                                         // (it shares its memory with the pool's)
        }
        return QImage(size, QImage::Format_RGB32);
    }

    bool drawWithCard(mpv_render_context* r, QOpenGLContext* context, QImage* out)
    {
        QOpenGLFunctions* gl = context->functions();
        if (m_targetSize != out->size()) {                    // a picture on the card to draw into
            if (!m_target) gl->glGenFramebuffers(1, &m_target);
            if (!m_texture) gl->glGenTextures(1, &m_texture);
            gl->glBindTexture(GL_TEXTURE_2D, m_texture);
            gl->glTexImage2D(GL_TEXTURE_2D, 0, kRgba8, out->width(), out->height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl->glBindTexture(GL_TEXTURE_2D, 0);
            gl->glBindFramebuffer(GL_FRAMEBUFFER, m_target);
            gl->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
            const bool whole = gl->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
            if (!whole) return false;
            m_targetSize = out->size();
        }
        mpv_opengl_fbo fbo{int(m_target), out->width(), out->height(), kRgba8};
        int flip = 0;                                         // (read back from the bottom up, it's upright)
        mpv_render_param p[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo}, {MPV_RENDER_PARAM_FLIP_Y, &flip}, {MPV_RENDER_PARAM_INVALID, nullptr}};
        if (g_lib.mpv_render_context_render(r, p) < 0) return false;
        gl->glBindFramebuffer(GL_FRAMEBUFFER, m_target);
        gl->glPixelStorei(GL_PACK_ALIGNMENT, 4);
        gl->glReadPixels(0, 0, out->width(), out->height(), kBgra, GL_UNSIGNED_BYTE, const_cast<uchar*>(out->constBits()));
        gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        while (gl->glGetError() != GL_NO_ERROR) { }           // (one left over from the library's drawing says nothing about this)
        return true;
    }

    bool drawWithProcessor(mpv_render_context* r, QImage* out)
    {
        int size[2] = {out->width(), out->height()};
        size_t stride = size_t(out->bytesPerLine());
        mpv_render_param p[] = {{MPV_RENDER_PARAM_SW_SIZE, size}, {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")}, {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                {MPV_RENDER_PARAM_SW_POINTER, const_cast<uchar*>(out->constBits())}, {MPV_RENDER_PARAM_INVALID, nullptr}};
        return g_lib.mpv_render_context_render(r, p) >= 0;
    }

    static constexpr int kRgba8 = 0x8058, kBgra = 0x80E1;     // (GL_RGBA8, GL_BGRA: not in every platform's header)

    VideoEngine* m_engine;
    mpv_handle* m_mpv;
    GLuint m_target = 0, m_texture = 0;
    QSize m_targetSize;
    std::unique_ptr<QOffscreenSurface> m_surface;
    mutable QMutex m_mutex;
    QWaitCondition m_wake;
    QSize m_size{320, 180};                                   // (until a widget says its own)
    QImage m_front, m_pool[4];
    bool m_quit = false, m_news = false, m_redraw = false, m_ready = false;
    std::atomic_bool m_gl{false}, m_told{false};
};

// ---------------------------------------------------------------------------------------------------------------
// The library

bool VideoEngine::load(const QString& file, QString* why)
{
    if (g_lib.loaded) return true;
    QStringList tried;
    const auto from = [&](QLibrary& l) {
        if (l.load() && resolve(l)) return true;
        tried << (l.isLoaded() ? QStringLiteral("%1 is another version than this program needs.").arg(l.fileName()) : l.errorString());
        return false;
    };
    if (!file.isEmpty()) {
        QLibrary l(file);
        if (from(l)) return true;
    }
#ifndef Q_OS_WIN
    for (const int version : {2, 1}) {
        QLibrary l(QStringLiteral("mpv"), version);
        if (from(l)) return true;
    }
#endif
    if (why) *why = tried.isEmpty() ? QStringLiteral("The player isn't there yet.") : tried.first();
    return false;
}

bool VideoEngine::isLoaded() { return g_lib.loaded; }
void VideoEngine::setSilent(bool on) { g_silent = on; }

QString VideoEngine::version()
{
    if (!g_lib.loaded) return {};
    mpv_handle* h = g_lib.mpv_create();
    if (!h) return {};
    const QString v = g_lib.mpv_initialize(h) >= 0 ? textOf(h, "mpv-version") : QString();
    g_lib.mpv_terminate_destroy(h);
    return v;
}

VideoEngine::VideoEngine(QObject* parent) : QObject(parent)
{
    if (!g_lib.loaded) return;
#ifndef Q_OS_WIN
    std::setlocale(LC_NUMERIC, "C");                          // the library asks for it: "1.5", never "1,5"
#endif
    m_mpv = g_lib.mpv_create();
    if (!m_mpv) return;
    const std::pair<const char*, const char*> options[] = {
        {"vo", "libmpv"},          {"hwdec", "auto-safe"},     {"keep-open", "yes"},     {"idle", "yes"},
        // Nothing of an mpv that is set up on this computer, and nothing that asks other sites.
        {"config", "no"},          {"load-scripts", "no"},     {"ytdl", "no"},           {"osc", "no"},
        {"input-default-bindings", "no"}, {"input-vo-keyboard", "no"}, {"terminal", "no"}, {"osd-level", "0"},
        {"sub-auto", "no"},        {"audio-file-auto", "no"},  {"cache", "auto"},        {"demuxer-max-bytes", "150MiB"},
        {"volume-max", "130"},     {"audio-client-name", APP_NAME}, {"network-timeout", "20"}, {"sub-visibility", "yes"},
    };
    for (const auto& [name, value] : options) g_lib.mpv_set_option_string(m_mpv, name, value);
    if (g_silent) g_lib.mpv_set_option_string(m_mpv, "ao", "null");
    if (g_lib.mpv_initialize(m_mpv) < 0) {
        g_lib.mpv_terminate_destroy(std::exchange(m_mpv, nullptr));
        return;
    }
    for (const char* name : {"time-pos", "duration", "demuxer-cache-time", "speed", "volume"}) g_lib.mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_DOUBLE);
    for (const char* name : {"pause", "mute", "paused-for-cache", "eof-reached"}) g_lib.mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_FLAG);
    for (const char* name : {"dwidth", "dheight"}) g_lib.mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_INT64);
    for (const char* name : {"track-list", "chapter-list"}) g_lib.mpv_observe_property(m_mpv, 0, name, MPV_FORMAT_STRING);
    g_lib.mpv_stream_cb_add_ro(m_mpv, "packrat", this, &VideoEngine::openReader);
    m_painter = std::make_unique<VideoPainter>(this, m_mpv);
    m_painter->start();
    m_painter->waitUntilReady();
    g_lib.mpv_set_wakeup_callback(m_mpv, [](void* self) {
        auto* e = static_cast<VideoEngine*>(self);
        QMetaObject::invokeMethod(e, [e] { e->drain(); }, Qt::QueuedConnection);
    }, this);
}

VideoEngine::~VideoEngine()
{
    if (!m_mpv) return;
    letReaderGo();
    g_lib.mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
    m_painter.reset();                                        // (its part of the library ends before the library's own)
    g_lib.mpv_terminate_destroy(m_mpv);
}

// ---------------------------------------------------------------------------------------------------------------
// A film that is read piece by piece

int VideoEngine::openReader(void* self, char*, mpv_stream_cb_info* info)
{
    auto* e = static_cast<VideoEngine*>(self);
    std::shared_ptr<Reader> r;
    {
        const QMutexLocker hold(&e->m_readerLock);
        r = e->m_reader;
    }
    if (!r || r->size() < 0) return MPV_ERROR_LOADING_FAILED;
    using Held = std::shared_ptr<Reader>;                     // (it stays until the library has closed it, whatever is opened next)
    info->cookie = new Held(std::move(r));
    info->read_fn = [](void* c, char* to, uint64_t most) -> int64_t { return (*static_cast<Held*>(c))->read(to, qint64(qMin<uint64_t>(most, 1u << 30))); };
    info->seek_fn = [](void* c, int64_t at) -> int64_t { return (*static_cast<Held*>(c))->seek(at) ? at : int64_t(MPV_ERROR_GENERIC); };
    info->size_fn = [](void* c) -> int64_t { return (*static_cast<Held*>(c))->size(); };
    info->cancel_fn = [](void* c) { (*static_cast<Held*>(c))->cancel(); };
    info->close_fn = [](void* c) { delete static_cast<Held*>(c); };
    return 0;
}

void VideoEngine::letReaderGo()
{
    std::shared_ptr<Reader> last;
    {
        const QMutexLocker hold(&m_readerLock);
        last = std::exchange(m_reader, nullptr);
    }
    if (last) last->cancel();
}

// ---------------------------------------------------------------------------------------------------------------
// What it is told

void VideoEngine::command(const QStringList& words)
{
    if (!m_mpv) return;
    QList<QByteArray> bytes;
    for (const QString& w : words) bytes << w.toUtf8();
    QVector<const char*> args;
    for (const QByteArray& b : std::as_const(bytes)) args << b.constData();
    args << nullptr;
    g_lib.mpv_command_async(m_mpv, 0, args.data());
}

void VideoEngine::set(const char* name, const QString& value)
{
    if (!m_mpv) return;
    const QByteArray v = value.toUtf8();
    const char* s = v.constData();
    g_lib.mpv_set_property_async(m_mpv, 0, name, MPV_FORMAT_STRING, &s);
}

void VideoEngine::open(const Film& film)
{
    if (!m_mpv) return;
    letReaderGo();
    m_open = true;
    m_shown = m_ended = false;
    forget();
    m_wantSound = film.soundIndex;
    m_wantSubtitle = film.subtitleIndex;
    m_at = film.start;
    m_far = film.reader || film.address.startsWith(QLatin1String("http"));
    // The headers are lists for the library: one after the other, so a comma in one of them stays a comma.
    command({QStringLiteral("change-list"), QStringLiteral("http-header-fields"), QStringLiteral("clr"), QString()});
    for (const QString& h : film.headers) command({QStringLiteral("change-list"), QStringLiteral("http-header-fields"), QStringLiteral("append"), h});
    command({QStringLiteral("change-list"), QStringLiteral("sub-files"), QStringLiteral("clr"), QString()});
    for (const QString& s : film.subtitles) command({QStringLiteral("change-list"), QStringLiteral("sub-files"), QStringLiteral("append"), s});
    set("user-agent", QStringLiteral(APP_NAME "/" APP_VERSION));
    set("force-media-title", film.title);
    set("sub-auto", film.besides ? QStringLiteral("fuzzy") : QStringLiteral("no"));
    set("start", film.start > 0 ? QString::number(film.start, 'f', 3) : QStringLiteral("none"));
    set("alang", film.sound);
    set("slang", film.subtitle == QLatin1String("no") ? QString() : film.subtitle);
    set("aid", QStringLiteral("auto"));
    set("sid", film.subtitle == QLatin1String("no") ? QStringLiteral("no") : QStringLiteral("auto"));
    setSubtitleDelay(0);
    setPaused(film.paused);
    if (film.reader) {
        const QMutexLocker hold(&m_readerLock);
        m_reader = film.reader;
    }
    command({QStringLiteral("loadfile"), film.reader ? QStringLiteral("packrat://film") : film.address, QStringLiteral("replace")});
    emit changed();
    emit moved();
}

void VideoEngine::stop()
{
    if (!m_open) return;
    m_open = m_ended = false;
    letReaderGo();
    command({QStringLiteral("stop")});
    forget();
    emit ended(End::Stopped, {});
}

// The next film begins without anything of the last one.
void VideoEngine::forget()
{
    m_at = m_length = m_loadedTo = 0;
    m_filmSize = {};
    m_sounds.clear();
    m_subtitles.clear();
    m_chapters.clear();
    if (m_painter) m_painter->clear();
}

void VideoEngine::setPaused(bool on)
{
    m_held = on;
    set("pause", on ? QStringLiteral("yes") : QStringLiteral("no"));
}

void VideoEngine::seek(double seconds, bool exact)
{
    if (!m_open) return;
    if (m_ended && seconds > m_length - 0.3) return;          // (it's there already, and the library wouldn't say so again)
    m_at = m_length > 0 ? std::clamp(seconds, 0.0, m_length) : qMax(0.0, seconds);
    if (std::exchange(m_ended, false)) setPaused(false);      // back into a film that was over: it goes on from there
    command({QStringLiteral("seek"), QString::number(m_at, 'f', 3), exact ? QStringLiteral("absolute+exact") : QStringLiteral("absolute+keyframes")});
    emit moved();
}

void VideoEngine::skip(double seconds) { seek(m_at + seconds); }

void VideoEngine::setVolume(int percent) { set("volume", QString::number(std::clamp(percent, 0, 130))); }
void VideoEngine::setMuted(bool on) { set("mute", on ? QStringLiteral("yes") : QStringLiteral("no")); }
void VideoEngine::setSpeed(double times) { set("speed", QString::number(std::clamp(times, 0.25, 4.0), 'f', 2)); }
void VideoEngine::setSound(int track) { set("aid", QString::number(track)); }
void VideoEngine::setSubtitle(int track) { set("sid", track > 0 ? QString::number(track) : QStringLiteral("no")); }
void VideoEngine::addSubtitle(const QString& address, const QString& title, const QString& language) { command({QStringLiteral("sub-add"), address, QStringLiteral("select"), title, language}); }

void VideoEngine::setSubtitleSize(double times)
{
    m_subtitleSize = std::clamp(times, 0.4, 3.0);
    set("sub-scale", QString::number(m_subtitleSize, 'f', 2));
    emit changed();
}

void VideoEngine::setSubtitleRoom(double share)
{
    const int at = 100 - qRound(qBound(0.0, share, 0.5) * 100);
    if (std::exchange(m_subtitlePlace, at) != at) set("sub-pos", QString::number(at));
}

void VideoEngine::setSubtitleDelay(double seconds)
{
    m_subtitleDelay = qBound(-600.0, seconds, 600.0);
    set("sub-delay", QString::number(m_subtitleDelay, 'f', 2));
    emit changed();
}

QString VideoEngine::decoder() const
{
    const QString d = m_mpv ? textOf(m_mpv, "hwdec-current") : QString();
    return d == QLatin1String("no") ? QString() : d;
}

int VideoEngine::dropped() const { return m_mpv ? textOf(m_mpv, "frame-drop-count").toInt() : 0; }

void VideoEngine::setPictureSize(const QSize& pixels)
{
    if (m_painter) m_painter->setSize(pixels);
}

QImage VideoEngine::picture() const { return m_painter ? m_painter->picture() : QImage(); }
QString VideoEngine::painter() const { return m_painter && m_painter->usesGraphicsCard() ? QStringLiteral("OpenGL") : QStringLiteral("processor"); }

// ---------------------------------------------------------------------------------------------------------------
// What it says

void VideoEngine::drain()
{
    const QPointer<VideoEngine> self(this);                   // (an answer to a signal may close the player)
    while (self && m_mpv) {
        const mpv_event* e = g_lib.mpv_wait_event(m_mpv, 0);
        if (e->event_id == MPV_EVENT_NONE) return;
        if (e->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            property(*static_cast<const mpv_event_property*>(e->data));
        } else if (e->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            if (m_open && !std::exchange(m_shown, true)) emit opened();
        } else if (e->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(e->data);
            if (end->reason != MPV_END_FILE_REASON_ERROR || !m_open) continue;   // (a film that is over stays on its last picture: eof-reached)
            m_open = false;
            const int code = end->error;
            const QString its = m_reader ? m_reader->problem() : QString();
            letReaderGo();
            emit ended(End::Failed, !its.isEmpty()                         ? its
                                    : code == MPV_ERROR_LOADING_FAILED      ? QStringLiteral("It couldn't be opened. The file may be damaged, or the server didn't send it.")
                                    : code == MPV_ERROR_UNKNOWN_FORMAT    ? QStringLiteral("This isn't a film or a sound the player knows.")
                                    : code == MPV_ERROR_NOTHING_TO_PLAY   ? QStringLiteral("There is no picture and no sound in it.")
                                                                          : QStringLiteral("It stopped: %1.").arg(QString::fromUtf8(g_lib.mpv_error_string(code))));
        }
    }
}

void VideoEngine::property(const mpv_event_property& p)
{
    const QLatin1String name(p.name);
    if (p.format == MPV_FORMAT_NONE || !p.data) return;
    if (p.format == MPV_FORMAT_DOUBLE) {
        const double v = *static_cast<const double*>(p.data);
        if (name == QLatin1String("speed") || name == QLatin1String("volume")) {
            if (name == QLatin1String("speed")) m_speed = v;
            else m_volume = qRound(v);
            return void(emit changed());
        }
        if (!m_open) return;
        (name == QLatin1String("time-pos") ? m_at : name == QLatin1String("duration") ? m_length : m_loadedTo) = v;
        emit moved();
    } else if (p.format == MPV_FORMAT_FLAG) {
        const bool on = *static_cast<const int*>(p.data) != 0;
        if (name == QLatin1String("eof-reached")) {
            if (!m_open || m_ended == on) return;
            // For the library a line that broke is the end of the film, too: it isn't one that was watched to its end.
            const QString its = m_reader ? m_reader->problem() : QString();
            if (on && (!its.isEmpty() || (m_far && m_length > 0 && m_at < m_length - qMax(5.0, m_length * 0.05)))) {
                m_open = false;
                letReaderGo();
                command({QStringLiteral("stop")});
                if (!its.isEmpty()) return void(emit ended(End::Failed, its));
                return void(emit ended(End::Broke, QStringLiteral("It stopped before its end: the server doesn't send the rest of it, or the file is damaged.")));
            }
            m_ended = on;
            if (on) emit ended(End::Finished, {});            // (it stays open: it can be gone back in)
            else emit changed();
            return;
        }
        (name == QLatin1String("pause") ? m_paused : name == QLatin1String("mute") ? m_muted : m_waiting) = on;
        emit changed();
    } else if (p.format == MPV_FORMAT_INT64) {
        const int v = int(*static_cast<const int64_t*>(p.data));
        (name == QLatin1String("dwidth") ? m_filmSize.rwidth() : m_filmSize.rheight()) = v;
        emit changed();
    } else if (p.format == MPV_FORMAT_STRING) {
        const QJsonArray list = QJsonDocument::fromJson(QByteArray(*static_cast<char* const*>(p.data))).array();
        if (name == QLatin1String("chapter-list")) {
            m_chapters.clear();
            for (const QJsonValue& v : list) m_chapters << Chapter{v[QLatin1String("time")].toDouble(), v[QLatin1String("title")].toString()};
        } else {
            m_sounds.clear();
            m_subtitles.clear();
            for (const QJsonValue& v : list) {
                const QString type = v[QLatin1String("type")].toString();
                if (type != QLatin1String("audio") && type != QLatin1String("sub")) continue;
                Track t;
                t.id = v[QLatin1String("id")].toInt();
                t.index = v[QLatin1String("external")].toBool() ? -1 : v[QLatin1String("ff-index")].toInt(-1);
                t.title = v[QLatin1String("title")].toString();
                t.language = v[QLatin1String("lang")].toString();
                t.codec = v[QLatin1String("codec")].toString();
                t.channels = v[QLatin1String("demux-channel-count")].toInt();
                t.chosen = v[QLatin1String("selected")].toBool();
                t.isDefault = v[QLatin1String("default")].toBool();
                t.forced = v[QLatin1String("forced")].toBool();
                t.external = v[QLatin1String("external")].toBool();
                (type == QLatin1String("audio") ? m_sounds : m_subtitles) << t;
            }
            // The streams that were asked for, once: afterwards the user chooses.
            for (const Track& t : std::as_const(m_sounds))
                if (m_wantSound >= 0 && t.index == m_wantSound && !t.chosen) setSound(t.id);
            for (const Track& t : std::as_const(m_subtitles))
                if (m_wantSubtitle >= 0 && t.index == m_wantSubtitle && !t.chosen) setSubtitle(t.id);
            if (!m_sounds.isEmpty()) m_wantSound = m_wantSubtitle = -1;
        }
        emit changed();
    }
}
