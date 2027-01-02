// What the phone app's screens (QML) talk to: "App" there. It holds the parts (server, files, config files, services,
// network, console), the look, the settings, and the questions and messages to the user.
#pragma once

#include "PhoneConfigs.h"
#include "PhoneConsole.h"
#include "PhoneDocker.h"
#include "PhoneFiles.h"
#include "PhonePicture.h"
#include "PhoneGuide.h"
#include "PhoneJellyfin.h"
#include "PhoneNetwork.h"
#include "PhoneOverview.h"
#include "PhoneServer.h"
#include "PhoneServices.h"
#include "PhoneStay.h"
#include "PhoneStore.h"
#include "PhoneTailscale.h"
#include "ScrollShot.h"

#include <QMargins>
#include <QQueue>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

class PhoneApp : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON
    Q_PROPERTY(PhoneServer* server READ server CONSTANT)
    Q_PROPERTY(PhoneOverview* overview READ overview CONSTANT)
    Q_PROPERTY(PhoneFiles* files READ files CONSTANT)
    Q_PROPERTY(PhonePicture* picture READ picture CONSTANT)
    Q_PROPERTY(PhoneConfigs* configs READ configs CONSTANT)
    Q_PROPERTY(PhoneServices* services READ services CONSTANT)
    Q_PROPERTY(PhoneNetwork* network READ network CONSTANT)
    Q_PROPERTY(PhoneTailscale* tailscale READ tailscale CONSTANT)
    Q_PROPERTY(PhoneDocker* docker READ docker CONSTANT)
    Q_PROPERTY(PhoneJellyfin* jellyfin READ jellyfin CONSTANT)
    Q_PROPERTY(PhoneConsole* console READ console CONSTANT)
    Q_PROPERTY(PhoneGuide* guide READ guide CONSTANT)
    Q_PROPERTY(ScrollShot* scrollShot READ scrollShot CONSTANT)

    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY themeChanged)
    Q_PROPERTY(bool dark READ dark NOTIFY themeChanged)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY themeChanged)
    Q_PROPERTY(QString themeName READ themeName NOTIFY themeChanged)
    Q_PROPERTY(QVariantList themes READ themeList CONSTANT)
    Q_PROPERTY(double fontScale READ fontScale NOTIFY fontScaleChanged)

    Q_PROPERTY(bool ready READ ready NOTIFY insetsChanged)             // how large the phone's bars are is known: nothing shows before
    Q_PROPERTY(int safeTop READ safeTop NOTIFY insetsChanged)
    Q_PROPERTY(int safeBottom READ safeBottom NOTIFY insetsChanged)
    Q_PROPERTY(int safeLeft READ safeLeft NOTIFY insetsChanged)
    Q_PROPERTY(int safeRight READ safeRight NOTIFY insetsChanged)
    Q_PROPERTY(int keyboard READ keyboard NOTIFY insetsChanged)         // its height over the window's bottom edge

    Q_PROPERTY(QVariantList servers READ servers NOTIFY serversChanged)
    Q_PROPERTY(QString keyText READ keyText NOTIFY settingsChanged)
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY settingsChanged)

    Q_PROPERTY(bool lock READ lock WRITE setLock NOTIFY settingsChanged)
    Q_PROPERTY(bool canLock READ canLock NOTIFY settingsChanged)        // the phone itself has a PIN, pattern or password
    Q_PROPERTY(bool allowDelete READ allowDelete WRITE setAllowDelete NOTIFY settingsChanged)
    Q_PROPERTY(int textSize READ textSize WRITE setTextSize NOTIFY settingsChanged)
    Q_PROPERTY(bool keepOn READ keepOn WRITE setKeepOn NOTIFY settingsChanged)

    Q_PROPERTY(bool canStay READ canStay CONSTANT)
    Q_PROPERTY(bool stay READ stay WRITE setStay NOTIFY settingsChanged)            // connected, while another app is in front
    Q_PROPERTY(bool mayNotify READ mayNotify NOTIFY settingsChanged)
    Q_PROPERTY(bool locked READ locked NOTIFY lockedChanged)
    Q_PROPERTY(QVariantMap question READ question NOTIFY questionChanged)
public:
    explicit PhoneApp(const QString& folder, QObject* parent = nullptr);
    ~PhoneApp() override;
    static PhoneApp* create(QQmlEngine*, QJSEngine*);

    PhoneStore& store() { return m_store; }
    PhoneServer* server() { return &m_server; }
    PhoneOverview* overview() { return &m_overview; }
    PhoneFiles* files() { return &m_files; }
    PhonePicture* picture() { return &m_picture; }
    PhoneConfigs* configs() { return &m_configs; }
    PhoneServices* services() { return &m_services; }
    PhoneNetwork* network() { return &m_network; }
    PhoneTailscale* tailscale() { return &m_tailscale; }
    PhoneDocker* docker() { return &m_docker; }
    PhoneJellyfin* jellyfin() { return &m_jellyfin; }
    ScrollShot* scrollShot() { return &m_scrollShot; }
    PhoneConsole* console() { return &m_console; }
    PhoneGuide* guide() { return &m_guide; }

    QString version() const;
    QVariantMap colors() const;
    bool dark() const;
    QString theme() const { return m_store.text(QStringLiteral("theme"), QStringLiteral("dark")); }
    void setTheme(const QString& key);
    QString themeName() const;
    QVariantList themeList() const;
    double fontScale() const { return m_fontScale; }

    bool ready() const { return m_ready; }
    int safeTop() const { return m_bars.top(); }
    int safeBottom() const { return m_bars.bottom(); }
    int safeLeft() const { return m_bars.left(); }
    int safeRight() const { return m_bars.right(); }
    int keyboard() const { return m_keyboard; }

    QVariantList servers() const;
    QString keyText() const;
    bool hasKey() const { return !m_store.publicKeyLine().isEmpty(); }

    bool lock() const { return m_store.on(QStringLiteral("lock"), true); }
    void setLock(bool on);
    bool canLock() const;
    bool allowDelete() const { return m_store.on(QStringLiteral("allow_delete"), false); }
    void setAllowDelete(bool on);
    int textSize() const { return m_store.number(QStringLiteral("text_size"), 14); }
    void setTextSize(int s);
    bool keepOn() const { return m_store.on(QStringLiteral("keep_on"), true); }
    void setKeepOn(bool on);

    bool canStay() const { return android_system::canStay(); }
    bool stay() const { return m_stay.on(); }
    void setStay(bool on) { m_stay.setOn(on); }
    bool mayNotify() const { return android_system::mayNotify(); }
    Q_INVOKABLE void askToNotify() { m_stay.askToNotify(); }

    bool locked() const { return m_locked; }
    QVariantMap question() const;

    void begin();                                                       // the window is there: unlock, then connect
    void setActive(bool active);
    void link(const QString& code);                                     // Add to Phone's code, scanned or as a link

    // What's asked can be shown (and answered) only one at a time: the others wait.
    void ask(const Question& q, Answer a);

    Q_INVOKABLE void answer(int id, int button, const QString& typed);
    Q_INVOKABLE QString wrongWith(int id, const QString& typed) const;      // the open question's: what's wrong with what was typed
    Q_INVOKABLE void unlock();
    // f: name, host, tailscale, user, port, media, password, trusted. Returns what's wrong with each of them (by its key).
    Q_INVOKABLE QVariantMap checkServer(const QVariantMap& f) const;
    // Returns what's wrong with it, or nothing (saved).
    Q_INVOKABLE QString saveServer(const QVariantMap& f, const QString& old);
    Q_INVOKABLE QString holdsText(const QString& holds) const;         // what a media folder holds: "TV Shows"
    Q_INVOKABLE QString guessHolds(const QString& folder) const;       // by its name; empty: it doesn't say
    Q_INVOKABLE QVariantMap serverFields(const QString& name) const;
    Q_INVOKABLE void removeServer(const QString& name);
    // Its Read Only switch. Off asks first; on is refused while something is being changed there. (servers() says how it is.)
    Q_INVOKABLE void setReadOnly(const QString& name, bool on);
    Q_INVOKABLE void scan();
    Q_INVOKABLE void copyKey();
    Q_INVOKABLE void setConsoleShown(bool on);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void windowTurned();

signals:
    void themeChanged();
    void fontScaleChanged();
    void insetsChanged();
    void serversChanged();
    void settingsChanged();
    void lockedChanged();
    void questionChanged();
    void said(const QString& text);
    void backPressed();
    void codeRead(const QVariantMap& fields);                           // Add a Server opens with these

private:
    void backToServer();
    void updateKeepOn();
    void watchNetwork();                                      // the phone's own: lost, there again, another one
    void setLocked(bool on);
    void applyBars();
    void readTextSize();

    PhoneStore m_store;
    PhoneServer m_server;
    PhoneFiles m_files;
    PhonePicture m_picture{m_files};
    PhoneConfigs m_configs;
    PhoneServices m_services;
    PhoneNetwork m_network;
    PhoneTailscale m_tailscale;
    PhoneConsole m_console;
    PhoneDocker m_docker;
    PhoneJellyfin m_jellyfin;
    PhoneOverview m_overview;
    PhoneGuide m_guide;
    PhoneStay m_stay;
    ScrollShot m_scrollShot;

#ifdef Q_OS_ANDROID
    bool m_ready = false;
#else
    bool m_ready = true;
#endif
    QMargins m_bars;
    int m_keyboard = 0;
    double m_fontScale = 1;
    bool m_locked = false, m_unlocking = false, m_begun = false, m_consoleShown = false;
    QTimer m_noNetwork;                                       // looks whether there is one again
    qint64 m_away = 0;
    QString m_waitingLink;                                              // came while the app was locked
    struct Asked {
        int id;
        Question q;
        Answer a;
    };
    QQueue<Asked> m_asked;
    int m_nextId = 1;
};
