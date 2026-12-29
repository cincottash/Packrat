// The Tailscale screens: the user's whole network as Tailscale's website shows it, and changing it. Without a key the
// machines come from the server's own Tailscale; with one (made on the website once) everything comes from Tailscale.
//
// What can be done with a thing (a machine, a user, a nameserver...) is one list, actions(kind, id), that the screens show
// as a sheet; act(kind, id, key) does it. Whatever takes something away asks first; whatever needs something typed or
// ticked opens the form (TailscaleForm.qml).
#pragma once

#include "PhoneNetwork.h"
#include "PhoneServer.h"

#include "app/Tailnet.h"
#include "core/TailscaleWords.h"

#include <QVariantList>
#include <functional>

// The access rules as the editor's file (EditorPage.qml): what PhoneConfigs is for a config file.
class PhoneRules : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.tailscale.rulesFile")
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(bool opening READ opening NOTIFY fileChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY fileChanged)
    Q_PROPERTY(bool writable READ writable NOTIFY fileChanged)
public:
    PhoneRules(Tailnet& net, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    QString path() const { return QStringLiteral("Which machine may reach which"); }
    QString name() const { return QStringLiteral("Access Rules"); }
    bool opening() const { return m_opening; }
    bool saving() const { return m_saving; }
    bool writable() const { return m_net.whyNot("policy_file").isEmpty(); }

    Q_INVOKABLE void open();
    Q_INVOKABLE void save(const QString& text);
    Q_INVOKABLE void check(const QString& text);                     // Tailscale looks at it; nothing changes
    Q_INVOKABLE void close();

signals:
    void fileChanged();
    void textReady(const QString& text);
    void saved(const QString& text);
    void said(const QString& text);
    void openFailed();

private:
    void ready();
    Tailnet& m_net;
    std::function<void(const Question&, Answer)> m_ask;
    bool m_opening = false, m_saving = false;
    QByteArray m_tag;                // of the rules the editor's text was made from
};

class PhoneTailscale : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.tailscale")
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY keyChanged)
    Q_PROPERTY(bool mayChange READ mayChange NOTIFY keyChanged)
    Q_PROPERTY(QString keyText READ keyText NOTIFY keyChanged)           // "Look and change, until 3/29/2027"
    Q_PROPERTY(QString keyNotice READ keyNotice NOTIFY noticesChanged)   // it doesn't work, or ends soon
    Q_PROPERTY(QVariantList keyKinds READ keyKinds CONSTANT)
    Q_PROPERTY(bool keyBusy READ keyBusy NOTIFY keyStateChanged)
    Q_PROPERTY(QString keyError READ keyError NOTIFY keyStateChanged)

    Q_PROPERTY(QVariantMap notices READ notices NOTIFY noticesChanged)   // by tab: what stands there instead of its list
    Q_PROPERTY(bool loading READ loading NOTIFY noticesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)                   // a change is on its way
    Q_PROPERTY(QString summary READ summary NOTIFY machinesChanged)      // "3 of 5 connected"
    Q_PROPERTY(QString network READ network NOTIFY machinesChanged)      // "tail1234.ts.net"
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)

    Q_PROPERTY(QVariantList machines READ machines NOTIFY machinesChanged)
    Q_PROPERTY(QVariantMap machine READ machine NOTIFY machineChanged)   // the one that's open
    Q_PROPERTY(QString testText READ testText NOTIFY testChanged)
    Q_PROPERTY(int testState READ testState NOTIFY testChanged)          // 1: answers, -1: doesn't, 0: asking, or not asked

    Q_PROPERTY(QVariantList services READ services NOTIFY servicesChanged)
    Q_PROPERTY(QVariantMap dns READ dns NOTIFY dnsChanged)
    Q_PROPERTY(QVariantList users READ users NOTIFY usersChanged)
    Q_PROPERTY(QString rules READ rules NOTIFY rulesChanged)
    Q_PROPERTY(PhoneRules* rulesFile READ rulesFile CONSTANT)
    Q_PROPERTY(QVariantList log READ log NOTIFY logChanged)
    Q_PROPERTY(QString logDays READ logDays NOTIFY logChanged)
    Q_PROPERTY(QVariantList options READ options NOTIFY optionsChanged)
    Q_PROPERTY(QVariantMap signInDays READ signInDays NOTIFY optionsChanged)
    Q_PROPERTY(QVariantList keys READ keys NOTIFY keysChanged)
    Q_PROPERTY(QVariantList webhooks READ webhooks NOTIFY webhooksChanged)

    Q_PROPERTY(QVariantMap form READ form NOTIFY formChanged)            // title, text, yes, fields
    Q_PROPERTY(bool formBusy READ formBusy NOTIFY formStateChanged)
    Q_PROPERTY(QString formError READ formError NOTIFY formStateChanged)
public:
    PhoneTailscale(PhoneStore& store, PhoneServer& server, PhoneNetwork& network, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    Tailnet& net() { return m_net; }

    bool hasKey() const { return m_net.hasKey(); }
    bool mayChange() const { return m_net.mayChange(); }
    QString keyText() const;
    QString keyNotice() const;
    QVariantList keyKinds() const;
    bool keyBusy() const { return m_keyBusy; }
    QString keyError() const { return m_keyError; }
    QVariantMap notices() const;
    bool loading() const { return m_net.isLoading(); }
    bool busy() const { return m_busy > 0; }
    QString summary() const;
    QString network() const;
    QString search() const { return m_search; }
    void setSearch(const QString& text);
    QVariantList machines() const { return m_machines; }
    QVariantMap machine() const { return m_machine; }
    QString testText() const { return m_testText; }
    int testState() const { return m_testState; }
    QVariantList services() const { return m_services; }
    QVariantMap dns() const { return m_dns; }
    QVariantList users() const { return m_users; }
    QString rules() const { return m_net.rules(); }
    PhoneRules* rulesFile() { return &m_rules; }
    QVariantList log() const { return m_log; }
    QString logDays() const;
    QVariantList options() const { return m_options; }
    QVariantMap signInDays() const { return m_signInDays; }
    QVariantList keys() const { return m_keys; }
    QVariantList webhooks() const { return m_webhooks; }
    QVariantMap form() const;
    bool formBusy() const { return m_formBusy; }
    QString formError() const { return m_formError; }

    Q_INVOKABLE void look(const QString& tab);                       // the tab was opened: asked again after a minute
    Q_INVOKABLE void refresh(const QString& tab);
    Q_INVOKABLE void openMachine(const QString& id);
    Q_INVOKABLE void test();                                         // does the open machine answer?
    Q_INVOKABLE void copy(const QString& text);

    Q_INVOKABLE void openSite(const QString& page);                  // of Tailscale's website: "settings/keys"
    Q_INVOKABLE void useKey(const QString& key);                     // asked with first, kept when it works (keyTaken)
    Q_INVOKABLE void forgetKey();

    // [{key, text, icon, info, off, danger, checked}]; info: why it can't be done when it's off
    Q_INVOKABLE QVariantList actions(const QString& kind, const QString& id) const;
    Q_INVOKABLE void act(const QString& kind, const QString& id, const QString& key);
    Q_INVOKABLE void set(const QString& name, bool on);              // a switch: DNS's, the network's settings, "never"

    Q_INVOKABLE QString formProblem(const QVariantMap& values) const;
    Q_INVOKABLE void submitForm(const QVariantMap& values);
    Q_INVOKABLE void leaveForm() { ++m_formRound; }                  // left while it was asked for: its end is only said

    void showSample();                                               // a made-up network, for pictures

signals:
    void keyChanged();
    void keyStateChanged();
    void keyTaken();
    void noticesChanged();
    void busyChanged();
    void searchChanged();
    void machinesChanged();
    void machineChanged();
    void testChanged();
    void servicesChanged();
    void dnsChanged();
    void usersChanged();
    void rulesChanged();
    void logChanged();
    void optionsChanged();
    void keysChanged();
    void webhooksChanged();
    void formChanged();
    void formStateChanged();
    void formOpened();
    void formDone();
    void sheetWanted(const QString& title, const QString& info, const QString& kind, const QString& id);   // actions() of these next
    void consoleWanted();
    void keyWanted();                                                // another key: its screen
    void said(const QString& text);

private:
    struct Form {
        QString title, text, yes, done;
        QVariantList fields;                                         // {key, label, kind, value, placeholder, info, options, off}
        std::function<QString(const QVariantMap&)> problem;
        std::function<void(const QVariantMap&, Tailnet::Done)> work;
        std::function<void(const QString&)> after;                   // with what the work brought (a link, a new key)
    };
    void open(Form f);
    void partChanged(int part);
    void fillMachines();
    void fillMachine();
    void fillDns();
    void fillUsers();
    void fillOptions();
    void serverSaid(const core::TailscaleStatus& s);
    bool found(const QStringList& in) const;                         // by what's searched for
    core::SshProfile serverOf(const core::ts::Machine& m) const;     // the app's server that is this machine, if any
    QString whyNotMachine(const core::ts::Machine& m, const char* scope) const;
    Tailnet::Done told(const QString& done);                         // counts as busy until it's called
    void sure(const core::ts::Ask& ask, std::function<void()> yes);
    void once(const QString& title, const QString& text, const QString& secret);
    void saveDns(const core::ts::Dns& d, const QString& done) { m_net.setDns(d, told(done)); }
    void setTest(const QString& text, int state);
    void actMachine(const core::ts::Machine& m, const QString& key);
    void actUser(const QString& id, const QString& key);
    void actService(const QString& name, const QString& key);
    void openServiceForm(const core::ts::Service& s);
    void openMakeKey();
    void openWebhook();
    void openInvite();

    PhoneStore& m_store;
    PhoneServer& m_server;
    PhoneNetwork& m_network;
    std::function<void(const Question&, Answer)> m_ask;
    Tailnet m_net;
    PhoneRules m_rules;
    bool m_started = false, m_sample = false;
    QHash<QString, QDateTime> m_asked;                               // by tab
    bool m_keyBusy = false;
    QString m_keyError, m_search;
    int m_busy = 0;
    QVariantList m_machines, m_services, m_users, m_log, m_options, m_keys, m_webhooks;
    QVariantMap m_machine, m_dns, m_signInDays;
    QString m_open;                                                  // the open machine
    QString m_testText;
    int m_testState = 0, m_testRound = 0;
    Form m_form;
    bool m_formBusy = false;
    QString m_formError;
    int m_formRound = 0;
};
