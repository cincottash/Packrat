// The Jellyfin screens: who is watching, what is new, the libraries with their titles, and the scan. Jellyfin is asked over
// its own web interface with the same code as on the PC (app/JellyfinClient.h), signed in as the user.
//
// The sign-in belongs to the server it was made on. Its token is kept with the app's other secrets (Android's key store)
// and only ever goes along as a header. A Jellyfin on the server itself is asked at the address the SSH connection has
// just shown to be this server, at home or through Tailscale: a stranger's machine with the same address gets nothing.
#pragma once

#include "PhoneServer.h"

#include "app/JellyfinClient.h"

#include <QAbstractListModel>
#include <QTimer>
#include <QVariantList>

#include <memory>

// The titles of a library, or those found: a page of them at a time, more as they are scrolled to.
class JellyfinTitles : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS
public:
    enum Role { IdRole = Qt::UserRole, NameRole, InfoRole, PictureRole, IconRole, SquareRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool canFetchMore(const QModelIndex& parent) const override { return !parent.isValid() && m_items.size() < m_total; }
    void fetchMore(const QModelIndex& parent) override;
    void set(const QList<core::jelly::Item>& items, int total);
    void add(const QList<core::jelly::Item>& items, int total);

signals:
    void moreWanted();

private:
    QList<core::jelly::Item> m_items;
    int m_total = 0;
};

class PhoneJellyfin : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.jellyfin")
    Q_PROPERTY(bool sample READ sample NOTIFY changed)
    Q_PROPERTY(QString state READ stateName NOTIFY changed)          // out, asking, ready, away
    Q_PROPERTY(QString problem READ problem NOTIFY changed)          // away: why; out: why the sign-in ended, if it did
    Q_PROPERTY(QString summary READ summary NOTIFY changed)          // "Version 10.11, 2 are watching"
    Q_PROPERTY(QString user READ user NOTIFY changed)
    Q_PROPERTY(bool came READ came NOTIFY changed)                   // the first answers are there: the screen has its shape

    // Signing in
    Q_PROPERTY(QString address READ address NOTIFY changed)          // where it was found, or is most likely
    Q_PROPERTY(QString found READ found NOTIFY changed)              // "Media Server, version 10.11.0"; empty: nothing answered (yet)
    Q_PROPERTY(bool searching READ searching NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString wrong READ wrong NOTIFY changed)              // with the last try
    Q_PROPERTY(QString code READ code NOTIFY changed)                // Quick Connect's

    Q_PROPERTY(QVariantList watching READ watching NOTIFY watchingChanged)       // id, title, who, picture, icon, paused, control
    Q_PROPERTY(QVariantMap times READ times NOTIFY timesChanged)     // id -> text, share: apart, they change every few seconds
    Q_PROPERTY(QVariantList latest READ latest NOTIFY latestChanged) // id, name, info, picture, icon
    Q_PROPERTY(bool latestCame READ latestCame NOTIFY latestChanged)
    Q_PROPERTY(QVariantList libraries READ libraries NOTIFY librariesChanged)    // id, name, count, icon
    Q_PROPERTY(QString scan READ scanText NOTIFY scanChanged)        // "Last scan today at 6:58 PM", "Scanning, 42%"
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
    Q_PROPERTY(QString whyNoScan READ whyNoScan NOTIFY changed)      // empty: it can be started

    Q_PROPERTY(JellyfinTitles* titles READ titles CONSTANT)
    Q_PROPERTY(QString listTitle READ listTitle NOTIFY listChanged)
    Q_PROPERTY(QString listInfo READ listInfo NOTIFY listChanged)    // "1,204 titles"
    Q_PROPERTY(QString listNote READ listNote NOTIFY listChanged)    // why there is nothing in it
    Q_PROPERTY(bool listLoading READ listLoading NOTIFY listChanged)
    Q_PROPERTY(bool listSquare READ listSquare NOTIFY listChanged)   // album covers
    Q_PROPERTY(bool listSearches READ listSearches NOTIFY listChanged)
    Q_PROPERTY(QVariantMap details READ details NOTIFY detailsChanged)           // an opened title's id -> what its page shows

    Q_PROPERTY(int pictures READ pictures NOTIFY picturesChanged)    // counts up when some have arrived
public:
    PhoneJellyfin(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    ~PhoneJellyfin() override;

    bool sample() const { return m_sample; }
    QString stateName() const;
    QString problem() const;
    QString summary() const;
    QString user() const { return m_c ? m_c->user() : QString(); }
    bool came() const { return m_came; }
    QString address() const;
    QString found() const;
    bool searching() const { return m_searching; }
    bool busy() const { return m_busy; }
    QString wrong() const { return m_wrong; }
    QString code() const { return m_code; }
    QVariantList watching() const { return m_watching; }
    QVariantMap times() const { return m_times; }
    QVariantList latest() const { return m_latest; }
    bool latestCame() const { return m_latestCame; }
    QVariantList libraries() const { return m_libraries; }
    QString scanText() const { return m_scanText; }
    bool scanning() const { return m_scanning; }
    QString whyNoScan() const;
    JellyfinTitles* titles() { return &m_titles; }
    QString listTitle() const { return m_list.title; }
    QString listInfo() const;
    QString listNote() const;
    bool listLoading() const { return m_list.loading; }
    bool listSquare() const { return m_list.type == QLatin1String("MusicAlbum"); }
    bool listSearches() const { return m_list.kind != Kind::New; }
    QVariantMap details() const { return m_details; }
    int pictures() const { return m_pictures; }
    JellyfinClient* client() { return m_c.get(); }

    Q_INVOKABLE void look();                                         // the screen is there
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void tick();                                         // every 5 seconds while it shows
    void rest();                                                     // the app went to the back

    Q_INVOKABLE void signIn(const QString& address, const QString& name, const QString& password);
    Q_INVOKABLE void quickConnect(const QString& address);
    Q_INVOKABLE void stopQuickConnect();
    Q_INVOKABLE void signOut();                                      // after a question

    Q_INVOKABLE void pause(const QString& session);                  // or goes on
    Q_INVOKABLE void stop(const QString& session);                   // after a question
    Q_INVOKABLE void startScan();

    Q_INVOKABLE void openLibrary(const QString& id);                 // into the list
    Q_INVOKABLE void openNew();
    Q_INVOKABLE void openSearch();                                   // in all libraries
    Q_INVOKABLE void setSearch(const QString& text);
    Q_INVOKABLE void openTitle(const QString& id);                   // into details
    Q_INVOKABLE QString web(const QString& id = QString()) const;    // Jellyfin's own page of it, for the browser

    void showSample();                                               // a made-up server, for pictures
    static int portOf(const QString& containers);                    // of `docker ps`'s lines; 0: not said

signals:
    void changed();
    void watchingChanged();
    void timesChanged();
    void latestChanged();
    void librariesChanged();
    void scanChanged();
    void listChanged();
    void detailsChanged();
    void picturesChanged();
    void signedIn();
    void said(const QString& text);

private:
    enum class Kind { None, Library, New, All };
    struct List {
        Kind kind = Kind::None;
        QString id = {}, title = {}, type = {}, search = {}, problem = {};                    // type: what the library's titles are ("Movie"); empty: as its folders are
        int total = -1;
        bool loading = false;
        int round = 0;                                               // an answer to an earlier question is left alone
    };
    void drop();
    void make();
    void lookThere(const QString& id);                               // whether it is still this Jellyfin, before the sign-in is sent
    void nothingLeft();                                              // on the screen
    void hasCome();
    bool isOwn(const QString& address) const;                        // on the server itself, not somewhere else
    QString addressNow() const;
    QJsonObject kept() const;
    void keep(const QJsonObject& o);
    void searchFor();
    void ended(bool ok, const QString& why);
    void took(int part);
    void askAll();
    void askLatest();
    void fillWatching();
    void fillLibraries();
    void fillScan();
    void askList(bool more);
    void setDetails(const QString& id, const QVariantMap& m);
    void askInside(const core::jelly::Item& i);
    QVariantMap detailsOf(const core::jelly::Item& i) const;

    PhoneStore& m_store;
    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    Settings m_s;                                                    // only what the client reads and writes of it
    std::unique_ptr<JellyfinClient> m_c;
    QString m_of;                                                    // the saved server it belongs to
    bool m_sample = false, m_wanted = false, m_searching = false, m_busy = false, m_latestCame = false, m_scanning = false;
    bool m_came = false, m_checking = false;
    QString m_elsewhere;                                             // why it isn't there, or isn't the one it was
    JellyfinClient::Server m_foundServer;
    QString m_wrong, m_code, m_scanText;
    QVariantList m_watching, m_latest, m_libraries;
    QVariantMap m_times, m_details;
    JellyfinTitles m_titles;
    List m_list;
    QTimer m_typing, m_arrived;
    int m_pictures = 0, m_ticks = 0;
};
