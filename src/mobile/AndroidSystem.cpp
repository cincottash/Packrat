#include "AndroidSystem.h"

// Q_OS_ANDROID comes from Qt's headers, so one stands above (without it the Android part would silently be left out).
#include <QtGlobal>
#if defined(__ANDROID__) && !defined(Q_OS_ANDROID)
#error "Q_OS_ANDROID isn't defined on Android: a Qt header is missing above"
#endif

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QGuiApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QScreen>
#include <QWindow>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>
#include <qpa/qwindowsysteminterface.h>

#include <cmath>
#endif

namespace android_system {

#ifdef Q_OS_ANDROID

namespace {

const char* const kSystem = "org/cincottash/packrat/PhoneSystem";
const char* const kSecrets = "org/cincottash/packrat/Secrets";

std::function<void(Insets)> g_insets;
std::function<void()> g_back;
std::function<void(bool)> g_unlocked;
std::function<void(const QString&, const QString&)> g_scanned;
std::function<void(const QString&)> g_link;
std::function<void()> g_configuration;

QJniObject activity() { return QNativeInterface::QAndroidApplication::context(); }

bool failed()
{
    QJniEnvironment env;
    return env.checkAndClearExceptions();
}

QString text(jstring s) { return s ? QJniObject(s).toString() : QString(); }

// The Java side calls these on Android's main thread: everything goes on to the app's own thread, never waited for
// (the two threads waiting for each other freeze an app).
void later(std::function<void()> f) { QMetaObject::invokeMethod(qApp, std::move(f), Qt::QueuedConnection); }

void jniInsets(JNIEnv*, jclass, jint left, jint top, jint right, jint bottom, jint keyboard)
{
    later([=] {
        if (!g_insets) return;
        // Android gives the screen's own pixels; the interface works in device-independent ones.
        const qreal dpr = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->devicePixelRatio() : 1.0;
        auto dip = [dpr](int px) { return int(std::ceil(px / dpr)); };
        g_insets(Insets{QMargins(dip(left), dip(top), dip(right), dip(bottom)), dip(keyboard)});
    });
}

void jniBack(JNIEnv*, jclass)
{
    later([] {
        if (g_back) g_back();
    });
}

void jniUnlocked(JNIEnv*, jclass, jboolean ok)
{
    later([ok] {
        auto done = std::exchange(g_unlocked, {});
        if (done) done(ok);
    });
}

void jniScanned(JNIEnv*, jclass, jstring code, jstring error)
{
    const QString c = text(code), e = text(error);
    later([c, e] {
        auto done = std::exchange(g_scanned, {});
        if (done) done(c, e);
    });
}

void jniLink(JNIEnv*, jclass, jstring link)
{
    const QString l = text(link);
    later([l] {
        if (g_link) g_link(l);
    });
}

void jniConfiguration(JNIEnv*, jclass)
{
    later([] {
        if (g_configuration) g_configuration();
    });
}

void callWithActivity(const char* method)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kSystem, method, "(Landroid/app/Activity;)V", a.object());
    failed();
}

void callWithActivity(const char* method, bool on)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kSystem, method, "(Landroid/app/Activity;Z)V", a.object(), jboolean(on));
    failed();
}

QByteArray secret(const char* method, const QByteArray& in)
{
    if (in.isEmpty()) return {};
    QJniEnvironment env;
    jbyteArray a = env->NewByteArray(jsize(in.size()));
    env->SetByteArrayRegion(a, 0, jsize(in.size()), reinterpret_cast<const jbyte*>(in.constData()));
    const QJniObject r = QJniObject::callStaticObjectMethod(kSecrets, method, "([B)[B", a);
    env->DeleteLocalRef(a);
    if (env.checkAndClearExceptions() || !r.isValid()) return {};
    const auto out = r.object<jbyteArray>();
    QByteArray b(env->GetArrayLength(out), Qt::Uninitialized);
    env->GetByteArrayRegion(out, 0, jsize(b.size()), reinterpret_cast<jbyte*>(b.data()));
    return b;
}

}  // namespace

void setUp()
{
    QJniEnvironment env;
    const JNINativeMethod methods[] = {
        {"insets", "(IIIII)V", reinterpret_cast<void*>(jniInsets)},
        {"back", "()V", reinterpret_cast<void*>(jniBack)},
        {"unlocked", "(Z)V", reinterpret_cast<void*>(jniUnlocked)},
        {"scanned", "(Ljava/lang/String;Ljava/lang/String;)V", reinterpret_cast<void*>(jniScanned)},
        {"link", "(Ljava/lang/String;)V", reinterpret_cast<void*>(jniLink)},
        {"configuration", "()V", reinterpret_cast<void*>(jniConfiguration)},
    };
    if (!env.registerNativeMethods(kSystem, methods, int(std::size(methods)))) qWarning("PhoneSystem's native methods couldn't be registered");
    callWithActivity("install");
}

void watchInsets(std::function<void(Insets)> changed)
{
    g_insets = std::move(changed);
    askForInsets();
}

void askForInsets() { callWithActivity("askForInsets"); }
void setLightSystemBars(bool light) { callWithActivity("lightBars", light); }
void keepScreenOn(bool on) { callWithActivity("keepScreenOn", on); }
void leaveApp() { callWithActivity("leave"); }
void onBack(std::function<void()> back) { g_back = std::move(back); }

void showToast(const QString& t)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kSystem, "toast", "(Landroid/app/Activity;Ljava/lang/String;)V", a.object(),
                                       QJniObject::fromString(t).object<jstring>());
    failed();
}

QByteArray seal(const QByteArray& plain) { return secret("seal", plain); }
QByteArray unseal(const QByteArray& sealed) { return secret("unseal", sealed); }

bool hasScreenLock()
{
    const QJniObject a = activity();
    const bool yes = a.isValid() && QJniObject::callStaticMethod<jboolean>(kSystem, "hasScreenLock", "(Landroid/app/Activity;)Z", a.object());
    return !failed() && yes;
}

void askToUnlock(const QString& title, const QString& t, std::function<void(bool)> done)
{
    g_unlocked = std::move(done);
    const QJniObject a = activity();
    QJniObject::callStaticMethod<void>(kSystem, "askToUnlock", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;)V", a.object(),
                                       QJniObject::fromString(title).object<jstring>(), QJniObject::fromString(t).object<jstring>());
    if (failed()) jniUnlocked(nullptr, nullptr, false);
}

double fontScale()
{
    const QJniObject a = activity();
    const float f = a.isValid() ? QJniObject::callStaticMethod<jfloat>(kSystem, "fontScale", "(Landroid/app/Activity;)F", a.object()) : 1.0f;
    return failed() || f <= 0 ? 1.0 : double(f);
}

void followScale()
{
    const QJniObject a = activity();
    QScreen* s = QGuiApplication::primaryScreen();
    if (!a.isValid() || !s) return;
    const float density = QJniObject::callStaticMethod<jfloat>(kSystem, "density", "(Landroid/app/Activity;)F", a.object());
    const qreal dpi = density * s->handle()->logicalBaseDpi().first;
    if (failed() || density <= 0 || qAbs(s->handle()->logicalDpi().first - dpi) < 0.5) return;
    // Qt reads the scale only when the window's size in the screen's pixels changes as well.
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (!w->handle()) continue;
        const QRect r = w->handle()->geometry();
        QJniObject::callStaticMethod<void>("org/qtproject/qt/android/QtDisplayManager", "setApplicationDisplayMetrics", "(Landroid/app/Activity;II)V",
                                           a.object(), jint(r.width()), jint(r.height()));
        if (failed()) return;
        QWindowSystemInterface::handleScreenLogicalDotsPerInchChange(s, dpi, dpi);
        QWindowSystemInterface::handleWindowDevicePixelRatioChanged(w);
        QWindowSystemInterface::handleGeometryChange(w, r);
        QWindowSystemInterface::handleExposeEvent(w, QRect(QPoint(), r.size()));
    }
}

bool tailscaleInstalled()
{
    const QJniObject a = activity();
    const bool yes = a.isValid() && QJniObject::callStaticMethod<jboolean>(kSystem, "tailscaleInstalled", "(Landroid/app/Activity;)Z", a.object());
    return !failed() && yes;
}

void tailscaleTurn(bool on) { callWithActivity("tailscaleTurn", on); }
void openTailscale() { callWithActivity("openTailscale"); }

void scanCode(std::function<void(const QString&, const QString&)> done)
{
    g_scanned = std::move(done);
    callWithActivity("scan");
}

QString startLink()
{
    const QJniObject a = activity();
    if (!a.isValid()) return {};
    const QJniObject s = QJniObject::callStaticObjectMethod(kSystem, "startLink", "(Landroid/app/Activity;)Ljava/lang/String;", a.object());
    return failed() || !s.isValid() ? QString() : s.toString();
}

void onLink(std::function<void(const QString&)> link) { g_link = std::move(link); }
void onConfiguration(std::function<void()> changed) { g_configuration = std::move(changed); }

#else   // a PC: the screens can be looked at, without the phone's own functions

void setUp() {}
void watchInsets(std::function<void(Insets)>) {}
void askForInsets() {}
void followScale() {}
double fontScale() { return qEnvironmentVariableIsSet("YTA_FONT_SCALE") ? qEnvironmentVariable("YTA_FONT_SCALE").toDouble() : 1.0; }
void setLightSystemBars(bool) {}
void keepScreenOn(bool) {}
void showToast(const QString&) {}
void onBack(std::function<void()>) {}
void leaveApp() {}
QByteArray seal(const QByteArray& plain) { return plain; }
QByteArray unseal(const QByteArray& sealed) { return sealed; }
bool hasScreenLock() { return false; }
void askToUnlock(const QString&, const QString&, std::function<void(bool)> done) { done(true); }
bool tailscaleInstalled() { return true; }
void tailscaleTurn(bool) {}
void openTailscale() {}
void scanCode(std::function<void(const QString&, const QString&)> done) { done(QString(), QStringLiteral("There's no scanner on a PC.")); }
QString startLink() { return {}; }
void onLink(std::function<void(const QString&)>) {}
void onConfiguration(std::function<void()>) {}

#endif

}  // namespace android_system
