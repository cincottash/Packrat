// The phone app.
//
// On a PC (built with -DPHONE_PREVIEW=ON) its screens can be looked at without a phone: --screenshot <folder> draws them
// off-screen into PNG files and exits, never showing anything (with --data-folder, --size 412x892, --scale 3.5, --theme
// <key>, --screens home,files,..., --server name|host|tailscale|port|user|media, --key <private key file>). Problems are
// reported on the command line, never in a dialog.
#include "AndroidSystem.h"
#include "IconImages.h"
#include "JellyImages.h"
#include "PhoneApp.h"
#include "ThumbImages.h"

#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>
#include <functional>

namespace {

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool waitFor(const std::function<bool()>& done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) wait(20);
    return done();
}

int fail(const QString& message)
{
    std::fprintf(stderr, "%s\n", qPrintable(message));
    return 3;
}

int pictures(const QCommandLineParser& cli, PhoneApp& app, QQuickWindow* window)
{
    const QDir out(cli.value(QStringLiteral("screenshot")));
    QDir().mkpath(out.path());
    const QStringList size = cli.value(QStringLiteral("size")).split(QLatin1Char('x'));
    window->resize(size.value(0).toInt(), size.value(1).toInt());
    window->show();
    app.tailscale()->showSample();
    app.docker()->showSample();
    app.overview()->showSample();
    app.jellyfin()->showSample();
    wait(100);
    const QStringList server = cli.value(QStringLiteral("server")).split(QLatin1Char('|'));
    if (server.size() >= 5) {
        if (cli.isSet(QStringLiteral("key"))) {
            QFile f(cli.value(QStringLiteral("key")));
            QFile pub(cli.value(QStringLiteral("key")) + QStringLiteral(".pub"));
            if (!f.open(QIODevice::ReadOnly) || !pub.open(QIODevice::ReadOnly)) return fail(QStringLiteral("The key can't be read."));
            app.store().setSecret(QStringLiteral("phone-key"), QString::fromUtf8(f.readAll()));
            app.store().set(QStringLiteral("public_key"), QString::fromUtf8(pub.readAll()).trimmed());
            app.store().set(QStringLiteral("key_made"), QStringLiteral("2026-12-28"));
        }
        const QString wrong = app.saveServer({{QStringLiteral("name"), server.at(0)}, {QStringLiteral("host"), server.at(1)}, {QStringLiteral("tailscale"), server.at(2)},
                                              {QStringLiteral("port"), server.at(3)}, {QStringLiteral("user"), server.at(4)}, {QStringLiteral("media"), server.value(5)}}, {});
        if (!wrong.isEmpty()) return fail(wrong);
        // The local test server's key is new to it: trusted, as a user would.
        waitFor([&app] { return app.server()->isOn() || !app.question().isEmpty() || app.server()->stateName() == QLatin1String("failed"); }, 20000);
        if (!app.question().isEmpty()) app.answer(app.question().value(QStringLiteral("id")).toInt(), 0, {});
        if (!waitFor([&app] { return app.server()->isOn() && !app.server()->busy(); }, 20000)) std::fprintf(stderr, "not connected: %s\n", qPrintable(app.server()->error()));
    }
    for (const QString& screen : cli.value(QStringLiteral("screens")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        QVariant found;
        QMetaObject::invokeMethod(window, "showScreen", Q_RETURN_ARG(QVariant, found), Q_ARG(QVariant, screen));
        if (!found.toBool()) std::fprintf(stderr, "no screen %s\n", qPrintable(screen));
        wait(250);
        waitFor([&app] { return !app.server()->busy() && app.files()->settled(); }, 15000);
        wait(350);
        const QImage img = window->grabWindow();
        QString name = screen;
        for (QChar& c : name)
            if (!c.isLetterOrNumber()) c = QLatin1Char('-');
        const QString file = out.filePath(name.right(60) + QStringLiteral(".png"));
        if (img.isNull() || !img.save(file)) return fail(QStringLiteral("The picture couldn't be saved: %1").arg(file));
        std::printf("%s\n", qPrintable(file));
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    bool screenshot = false;
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "--screenshot") screenshot = true;
        if (QByteArray(argv[i]) == "--scale" && i + 1 < argc) qputenv("QT_SCALE_FACTOR", argv[i + 1]);
    }
    if (screenshot) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }
#ifdef Q_OS_ANDROID
    // Without it some keyboards go on guessing words in the console, where every letter counts.
    qputenv("QT_ANDROID_ENABLE_WORKAROUND_TO_DISABLE_PREDICTIVE_TEXT", "1");
#endif
    QGuiApplication gui(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral(APP_NAME));
    QGuiApplication::setOrganizationName(QStringLiteral(APP_ORG));
    QGuiApplication::setApplicationVersion(QStringLiteral(APP_VERSION));

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({QStringLiteral("data-folder"), QStringLiteral("Keep the app's data in this folder."), QStringLiteral("folder")});
    cli.addOption({QStringLiteral("screenshot"), QStringLiteral("Draw the screens into PNG files in this folder and exit."), QStringLiteral("folder")});
    cli.addOption({QStringLiteral("size"), QStringLiteral("With --screenshot: the window's size."), QStringLiteral("WxH"), QStringLiteral("412x892")});
    cli.addOption({QStringLiteral("scale"), QStringLiteral("With --screenshot: the screen's pixels per point."), QStringLiteral("factor")});
    cli.addOption({QStringLiteral("theme"), QStringLiteral("With --screenshot: the theme's key."), QStringLiteral("key")});
    cli.addOption({QStringLiteral("screens"), QStringLiteral("With --screenshot: which screens, comma-separated."), QStringLiteral("names"), QStringLiteral("home")});
    cli.addOption({QStringLiteral("server"), QStringLiteral("With --screenshot: a test server."), QStringLiteral("name|host|tailscale|port|user|media")});
    cli.addOption({QStringLiteral("key"), QStringLiteral("With --screenshot: the private key to sign in with."), QStringLiteral("file")});
    cli.process(gui);

    QString folder = cli.value(QStringLiteral("data-folder"));
    if (folder.isEmpty()) {
#ifndef Q_OS_ANDROID
        return fail(QStringLiteral("On a PC this is only a preview: give it a --data-folder of its own."));
#endif
        folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }

    for (const char* f : {":/fonts/JetBrainsMono-Regular.ttf", ":/fonts/JetBrainsMono-Bold.ttf"})
        if (QFontDatabase::addApplicationFont(QString::fromLatin1(f)) < 0) qWarning("The font %s couldn't be loaded", f);
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QFont ui = QGuiApplication::font();
    ui.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans")});
    QGuiApplication::setFont(ui);

    android_system::setUp();
    PhoneApp app(folder);
    if (cli.isSet(QStringLiteral("theme"))) app.setTheme(cli.value(QStringLiteral("theme")));

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &gui, [] { QCoreApplication::exit(4); }, Qt::QueuedConnection);
    engine.addImageProvider(QStringLiteral("icons"), new IconImages);   // the engine's from here on
    engine.addImageProvider(QStringLiteral("thumbs"), new ThumbImages(app.files()->thumbs()));
    engine.addImageProvider(QStringLiteral("picture"), new PictureImages(app.picture()));
    engine.addImageProvider(QStringLiteral("jellyfin"), new JellyImages(*app.jellyfin()));
    engine.loadFromModule("Packrat", "Main");
    if (engine.rootObjects().isEmpty()) return fail(QStringLiteral("The interface couldn't be loaded."));
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) return fail(QStringLiteral("No window."));

    if (screenshot) return pictures(cli, app, window);

    // Scrolling screenshots: Android is told where the list of the open screen is, and gets its pictures from there.
    ScrollShot* shot = app.scrollShot();
    QObject::connect(shot, &ScrollShot::areaChanged, shot, [shot] { android_system::setScrollArea(shot->area(), shot->whole(), shot->at()); });
    android_system::onScrollPieces({[shot] { shot->begin(); }, [shot](int top, int bottom, auto done) { shot->piece(top, bottom, std::move(done)); },
                                    [shot] { shot->end(); }});
    shot->watch(window);

    QObject::connect(&gui, &QGuiApplication::applicationStateChanged, &app, [&app](Qt::ApplicationState s) {
        // Only truly away counts: a dialog of Android's in front of the app makes it "inactive" too.
        if (s == Qt::ApplicationActive) app.setActive(true);
        else if (s == Qt::ApplicationSuspended || s == Qt::ApplicationHidden) app.setActive(false);
    });
    // The bars' sizes are known once the window is on the screen, and are others when the phone was turned.
    for (int ms : {200, 800, 2000}) QTimer::singleShot(ms, &app, &PhoneApp::windowTurned);
    QObject::connect(window, &QWindow::widthChanged, &app, [&app] {
        for (int ms : {100, 500}) QTimer::singleShot(ms, &app, &PhoneApp::windowTurned);
    });
    // After a new size (turned, or the keyboard of an Android before 15) the first picture may still be drawn into the
    // old size's surface, moved up or down. Nothing would draw it again until something on the screen changes.
    const auto drawAgain = [window] {
        for (int ms : {30, 150, 400, 1000}) QTimer::singleShot(ms, window, [window] { window->update(); });
    };
    QObject::connect(window, &QWindow::widthChanged, window, drawAgain);
    QObject::connect(window, &QWindow::heightChanged, window, drawAgain);
    QTimer::singleShot(0, &app, &PhoneApp::begin);
    return QGuiApplication::exec();
}
