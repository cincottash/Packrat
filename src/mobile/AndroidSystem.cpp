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

#include <cmath>
#endif

namespace android_system {

#ifdef Q_OS_ANDROID

namespace {

const char* const kSystem = "org/cincottash/packrat/PhoneSystem";
const char* const kSecrets = "org/cincottash/packrat/Secrets";
const char* const kPieces = "org/cincottash/packrat/ScrollPieces";
const char* const kStay = "org/cincottash/packrat/StayConnected";

std::function<void(Insets)> g_insets;
std::function<void()> g_back;
std::function<void(bool)> g_unlocked;
std::function<void(const QString&, const QString&)> g_scanned;
std::function<void(const QString&)> g_link;
std::function<void()> g_configuration;
std::function<void()> g_stayEnded;
ScrollPieces g_pieces;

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

void jniBegin(JNIEnv*, jclass)
{
    later([] {
        if (g_pieces.begin) g_pieces.begin();
        QJniObject::callStaticMethod<void>(kPieces, "ready", "()V");
        failed();
    });
}

void jniPiece(JNIEnv*, jclass, jint number, jint top, jint bottom)
{
    later([=] {
        const auto give = [number](const QImage& picture, int from, int to) {
            const QImage p = picture.isNull() ? picture : picture.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            QJniEnvironment env;
            // Rows without gaps: four bytes a pixel, always a multiple of four.
            jobject bytes = p.isNull() ? nullptr : env->NewDirectByteBuffer(const_cast<uchar*>(p.constBits()), jlong(p.sizeInBytes()));
            QJniObject::callStaticMethod<void>(kPieces, "give", "(ILjava/nio/ByteBuffer;III)V", number, bytes, jint(p.width()), jint(from), jint(to));
            if (bytes) env->DeleteLocalRef(bytes);
            failed();
        };
        if (g_pieces.piece) g_pieces.piece(top, bottom, give);
        else give({}, top, top);
    });
}

void jniEnd(JNIEnv*, jclass)
{
    later([] {
        if (g_pieces.end) g_pieces.end();
    });
}

void jniStayEnded(JNIEnv*, jclass)
{
    later([] {
        if (g_stayEnded) g_stayEnded();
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
    if (QNativeInterface::QAndroidApplication::sdkVersion() >= 31) {      // before that Android has no such class to extend
        const JNINativeMethod pieces[] = {
            {"begin", "()V", reinterpret_cast<void*>(jniBegin)},
            {"piece", "(III)V", reinterpret_cast<void*>(jniPiece)},
            {"end", "()V", reinterpret_cast<void*>(jniEnd)},
        };
        if (!env.registerNativeMethods(kPieces, pieces, int(std::size(pieces)))) qWarning("ScrollPieces' native methods couldn't be registered");
    }
    const JNINativeMethod ended[] = {{"ended", "()V", reinterpret_cast<void*>(jniStayEnded)}};
    if (!env.registerNativeMethods(kStay, ended, 1)) qWarning("StayConnected's native method couldn't be registered");
    callWithActivity("install");
}

bool canStay() { return true; }

void stay(const Stay& s)
{
    const QJniObject a = activity(), title = QJniObject::fromString(s.title), text = QJniObject::fromString(s.text);
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kStay, "set", "(Landroid/content/Context;ZLjava/lang/String;Ljava/lang/String;IZ)V", a.object(), jboolean(s.on),
                                       title.object<jstring>(), text.object<jstring>(), jint(s.percent), jboolean(s.busy));
    failed();
}

Stay stayForTests() { return {}; }
void endStayForTests() {}
void onStayEnded(std::function<void()> ended) { g_stayEnded = std::move(ended); }

void letGoOfFile(const QString& address)
{
    const QJniObject a = activity();
    if (!a.isValid() || !address.startsWith(QLatin1String("content:"))) return;
    const QJniObject uri = QJniObject::callStaticObjectMethod("android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
                                                              QJniObject::fromString(address).object<jstring>());
    const QJniObject resolver = a.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
    constexpr jint kReadAndWrite = 3;   // Intent.FLAG_GRANT_READ_URI_PERMISSION, ..._WRITE_...
    if (uri.isValid() && resolver.isValid()) resolver.callMethod<void>("releasePersistableUriPermission", "(Landroid/net/Uri;I)V", uri.object(), kReadAndWrite);
    failed();   // (there may have been none)
}

bool hasNetwork()
{
    const QJniObject a = activity();
    if (!a.isValid()) return false;
    const QJniObject manager = a.callObjectMethod("getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", QJniObject::fromString(QStringLiteral("connectivity")).object<jstring>());
    const QJniObject network = manager.isValid() ? manager.callObjectMethod("getActiveNetwork", "()Landroid/net/Network;") : QJniObject();
    return !failed() && network.isValid();
}

void letGoOfFilesBut(const QStringList& needed)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    const QJniObject resolver = a.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
    const QJniObject all = resolver.isValid() ? resolver.callObjectMethod("getPersistedUriPermissions", "()Ljava/util/List;") : QJniObject();
    const jint n = !failed() && all.isValid() ? all.callMethod<jint>("size", "()I") : 0;
    QStringList files;
    for (jint i = 0; i < n; ++i) {
        const QJniObject one = all.callObjectMethod("get", "(I)Ljava/lang/Object;", i);
        const QJniObject uri = one.isValid() ? one.callObjectMethod("getUri", "()Landroid/net/Uri;") : QJniObject();
        if (uri.isValid()) files << uri.toString();
    }
    failed();
    for (const QString& f : std::as_const(files))
        if (!needed.contains(f)) letGoOfFile(f);
}

void endAlerts()
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kSystem, "endAlerts", "(Landroid/content/Context;)V", a.object());
    failed();
}

bool alertsEndedForTests() { return false; }

bool mayNotify()
{
    const QJniObject a = activity();
    const bool yes = a.isValid() && QJniObject::callStaticMethod<jboolean>(kStay, "mayNotify", "(Landroid/content/Context;)Z", a.object());
    return !failed() && yes;
}

void askToNotify(bool page)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kStay, "askToNotify", "(Landroid/app/Activity;Z)V", a.object(), jboolean(page));
    failed();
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

void setScrollArea(const QRect& r, int whole, int at)
{
    const QJniObject a = activity();
    if (!a.isValid()) return;
    QJniObject::callStaticMethod<void>(kSystem, "scrollArea", "(Landroid/app/Activity;IIIIII)V", a.object(), jint(r.x()), jint(r.y()), jint(r.width()),
                                       jint(r.height()), jint(whole), jint(at));
    failed();
}

void onScrollPieces(ScrollPieces answers) { g_pieces = std::move(answers); }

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

bool showsWhatWasCopied() { return QNativeInterface::QAndroidApplication::sdkVersion() >= 33; }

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
double fontScale() { return qEnvironmentVariableIsSet("YTA_FONT_SCALE") ? qEnvironmentVariable("YTA_FONT_SCALE").toDouble() : 1.0; }
void setLightSystemBars(bool) {}
void keepScreenOn(bool) {}
void showToast(const QString&) {}
void setScrollArea(const QRect&, int, int) {}
void onScrollPieces(ScrollPieces) {}
void onBack(std::function<void()>) {}
void leaveApp() {}
QByteArray seal(const QByteArray& plain) { return plain; }
QByteArray unseal(const QByteArray& sealed) { return sealed; }
bool hasScreenLock() { return false; }
void askToUnlock(const QString&, const QString&, std::function<void(bool)> done) { done(true); }
bool showsWhatWasCopied() { return false; }
bool tailscaleInstalled() { return true; }
void tailscaleTurn(bool) {}
void openTailscale() {}
void scanCode(std::function<void(const QString&, const QString&)> done) { done(QString(), QStringLiteral("There's no scanner on a PC.")); }
QString startLink() { return {}; }
void onLink(std::function<void(const QString&)>) {}
void onConfiguration(std::function<void()>) {}

namespace {
Stay g_stay;
std::function<void()> g_stayEnded;
}
bool canStay() { return qEnvironmentVariableIsSet("YTA_STAY"); }
void stay(const Stay& s) { g_stay = s; }
Stay stayForTests() { return g_stay; }
void endStayForTests()
{
    if (g_stayEnded) g_stayEnded();
}
void onStayEnded(std::function<void()> ended) { g_stayEnded = std::move(ended); }
void letGoOfFile(const QString&) {}
void letGoOfFilesBut(const QStringList&) {}
bool hasNetwork() { return false; }
namespace {
bool g_alertsEnded = false;
}
void endAlerts() { g_alertsEnded = true; }
bool alertsEndedForTests() { return g_alertsEnded; }
bool mayNotify() { return true; }
void askToNotify(bool) {}

#endif

}  // namespace android_system
