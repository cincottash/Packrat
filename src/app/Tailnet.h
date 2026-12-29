// The user's Tailscale network, asked from Tailscale's API with a key the user made there once. The PC app's Tailscale page
// and the phone app's Tailscale screen both show this and change things through it.
//
// Two kinds of key, told apart by how they start: a trust credential's secret (tskey-client-...: it never runs out, and may
// do what was ticked when it was made, "Read" on everything for looking only) and a personal access token (tskey-api-...:
// its owner's rights, 90 days at most). Without a key only what the computer itself knows is there: its machines.
//
// Nothing here asks the user: whoever removes a machine or a user has asked first.
#pragma once

#include "core/Tailscale.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <functional>

class QNetworkAccessManager;

class Tailnet : public QObject {
    Q_OBJECT
public:
    enum Part { Machines, Services, Dns, Users, Rules, Log, Options, Keys, Webhooks, Invites, PartCount };
    struct Answer {
        int status = 0;              // 0: nothing answered
        QByteArray body, etag;
        QString error;               // in words, when it isn't ok
        bool ok() const { return status >= 200 && status < 300; }
    };
    using Done = std::function<void(bool ok, const QString& text)>;   // text: what went wrong

    explicit Tailnet(QObject* parent = nullptr);
    static void setAddressForTests(const QString& url);               // instead of https://api.tailscale.com
    // A made-up network for pictures of the app: these answers, and nothing is ever sent.
    void showSample(const QString& key, const QHash<int, QByteArray>& answers);

    // The key
    void setKey(const QString& key);                                  // empty: none any more
    void tryKey(const QString& key, Done done);                       // asked with it first; kept (setKey) when Tailscale takes it
    static QString keyProblem(const QString& key);                    // what's pasted isn't one: why; empty: it may be
    QString key() const { return m_key; }
    bool hasKey() const { return !m_key.isEmpty(); }
    bool isPersonal() const { return m_key.startsWith(QLatin1String("tskey-api-")); }
    QDateTime keyEnds() const { return m_keyEnds; }                   // a personal token's; otherwise not valid
    bool mayChange() const;                                           // anything at all
    bool may(const char* scope) const;                                // "devices:core", "dns", "users"...
    QString whyNot(const char* scope) const;                          // empty: it may

    // What this computer's own Tailscale says (`tailscale status --json`), or the server's
    void setHere(const core::TailscaleStatus& s);
    const core::TailscaleStatus& here() const { return m_here; }

    // Asks for one part of it; changed(part) when it's there or didn't come
    bool load(Part p);                                                // false: it can't be asked for
    void loadAgain();                                                 // every part that was asked for before
    bool isLoading(Part p) const { return m_loading.contains(p); }
    bool isLoading() const { return !m_loading.isEmpty(); }
    bool has(Part p) const { return m_has.contains(p); }
    QString problem(Part p) const { return m_problem[p]; }
    QDateTime readAt() const { return m_readAt; }

    QList<core::ts::Machine> machines() const { return m_machines; }  // with what this computer knows
    core::ts::Machine machine(const QString& nameOrId) const;
    QList<core::ts::User> users() const { return m_users; }
    QList<core::ts::Invite> invites() const { return m_invites; }     // a personal token only
    core::ts::Dns dns() const { return m_dns; }
    QList<core::ts::Service> services() const { return m_services; }
    QList<core::ts::Key> keys() const { return m_keys; }
    QList<core::ts::Webhook> webhooks() const { return m_webhooks; }
    QList<core::ts::LogEntry> log() const { return m_log; }
    int logDays() const { return m_logDays; }
    void setLogDays(int days);                                        // asks again
    QJsonObject options() const { return m_options; }
    QString rules() const { return m_rules; }
    QByteArray rulesTag() const { return m_rulesTag; }                // of just these: goes with them when they're saved

    // Changes. Each asks for its part again afterwards, and is done when that is here: what is changed next starts from it.
    void renameMachine(const QString& id, const QString& name, Done done);
    void setKeyNeverExpires(const QString& id, bool never, Done done);
    void endSignIn(const QString& id, Done done);
    void setRoutes(const QString& id, const QStringList& routes, Done done);
    void setAuthorized(const QString& id, bool on, Done done);
    void setTags(const QString& id, const QStringList& tags, Done done);
    void setAddress(const QString& id, const QString& ipv4, Done done);
    void removeMachine(const QString& id, Done done);
    // A link that lets someone else use this machine, by their own Tailscale (a personal token only). text: the link.
    void shareMachine(const QString& id, bool exitNodeToo, Done done);

    void setDns(const core::ts::Dns& dns, Done done);

    void setRole(const QString& user, const QString& role, Done done);
    void userAction(const QString& user, const char* action, Done done);     // approve, suspend, restore, delete
    void inviteUser(const QString& email, const QString& role, Done done);   // text: the link
    void cancelInvite(const QString& id, Done done);

    void saveService(const QString& oldName, const core::ts::Service& s, Done done);
    void removeService(const QString& name, Done done);

    void checkRules(const QString& text, Done done);
    // tag: of the rules the text was made from (rulesTag at that time). If they were changed since, nothing is saved.
    void saveRules(const QString& text, const QByteArray& tag, Done done);

    void setOption(const QString& name, const QJsonValue& value, Done done);
    // text: the new key itself, shown this once
    void makeAuthKey(const QString& description, int days, bool reusable, bool ephemeral, bool preapproved, const QStringList& tags, Done done);
    void removeKey(const QString& id, Done done);
    void addWebhook(const QString& url, const QString& provider, const QStringList& events, Done done);   // text: its secret
    void testWebhook(const QString& id, Done done);
    void removeWebhook(const QString& id, Done done);

    // Tailscale's own pages
    static QString page(const char* name);                            // "machines", "dns", "settings/keys"...

signals:
    void changed(int part);
    void keyChanged();

private:
    using Then = std::function<void(const Answer&)>;
    using Headers = QList<QPair<QByteArray, QByteArray>>;
    void call(const QByteArray& verb, const QString& path, const QByteArray& body, Then then, const Headers& headers = {});
    void send(const QByteArray& verb, const QString& path, const QByteArray& body, Then then, const Headers& headers, bool again);
    void withToken(std::function<void(const QString& error)> then);
    void change(const QByteArray& verb, const QString& path, const QByteArray& body, Part part, Done done);
    void take(Part p, const Answer& a);
    void readKeyEnd();
    void clear();
    static QString words(int status, const QByteArray& body, const QString& network);

    QNetworkAccessManager* m_net;
    QString m_key;
    bool m_sample = false;
    int m_round = 0;                 // a new key: what the old one's requests bring is thrown away
    QString m_token;                 // the one in use: the key itself, or the hour's one made with it
    QDateTime m_tokenEnds, m_keyEnds;
    QStringList m_scopes;            // what a trust credential may
    QList<std::function<void(const QString&)>> m_waiting;   // for the token being made

    core::TailscaleStatus m_here;
    QSet<int> m_loading, m_has;
    int m_asked[PartCount] = {};     // counts the requests for each: only the last one's answer counts
    QList<Done> m_after[PartCount];  // changes that are done when their part is here again
    QString m_problem[PartCount];
    QDateTime m_readAt;
    QList<core::ts::Machine> m_fromApi, m_machines;
    QList<core::ts::User> m_users;
    QList<core::ts::Invite> m_invites;
    core::ts::Dns m_dns;
    QList<core::ts::Service> m_services;
    QList<core::ts::Key> m_keys;
    QList<core::ts::Webhook> m_webhooks;
    QList<core::ts::LogEntry> m_log;
    int m_logDays = 7;
    QJsonObject m_options;
    QString m_rules;
    QByteArray m_rulesTag;
};
