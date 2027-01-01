// What the library has already, for Automatic Downloads: Jellyfin is asked for the titles of the rules (their seasons and
// episodes, or the film), and nothing is changed there. Without a Jellyfin that is signed in, the last Media Inspection says at
// least which episodes are missing.
#pragma once

#include "core/AutoRules.h"

#include <QHash>
#include <QObject>
#include <QStringList>

#include <memory>

class JellyfinClient;

class AutoLibrary : public QObject {
    Q_OBJECT
public:
    explicit AutoLibrary(QObject* parent = nullptr);
    void setJellyfin(JellyfinClient* c);
    void setCheckFile(const QString& path) { m_checkFile = path; }    // library_check.json
    void show(const core::autodl::Library& l);                        // a made-up one, for pictures

    // These titles are needed: what isn't known, or is older than kOld, is asked for. changed() when it is there.
    void want(const QStringList& titles);
    bool isAsking() const { return m_running > 0 || !m_queue.isEmpty() || m_reading; }
    const core::autodl::Library& now() const { return m_now; }
    // Why nothing of this title may be downloaded by itself now: whoever signed in to Jellyfin counts on it. Empty: nothing is
    // in the way. plain: the title as titles are compared.
    QString waits(const QString& plain) const;

    static constexpr int kOld = 15 * 60;                              // seconds
    static core::autodl::Library fromCheck(const QByteArray& file);   // library_check.json

signals:
    void changed();

private:
    struct Known {
        QDateTime at;
        core::autodl::Show show;
        QHash<QString, QString> films;
    };
    void stateChanged();
    void next();
    void ask(const QString& plain);
    void episodes(const QString& plain, const std::shared_ptr<Known>& k, QStringList series);
    void known(const QString& plain, const Known& k);
    void failed(const QString& plain);
    void put();
    void readCheck();

    JellyfinClient* m_jelly = nullptr;
    QString m_checkFile;
    bool m_shown = false, m_reading = false, m_checkRead = false;
    int m_running = 0, m_round = 0;
    QStringList m_queue;                                              // plain titles
    QHash<QString, Known> m_known;
    QHash<QString, QDateTime> m_failed;
    QSet<QString> m_wanted;
    core::autodl::Library m_check, m_now;
};
