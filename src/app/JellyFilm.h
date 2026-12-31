// A film, an episode or a song of the user's Jellyfin in the player, and what comes after it. The player gets the original
// file as it is; only when the user chooses a lower quality does the server convert it. Jellyfin is told how far it was
// played, as by its own apps, so that every device goes on from there.
#pragma once

#include "FilmSource.h"
#include "core/Jellyfin.h"

#include <QPointer>

class JellyfinClient;
class JellyActions;

class JellyFilm : public FilmSource {
    Q_OBJECT
public:
    // items: what is played one after the other. at: where the first one begins, seconds.
    JellyFilm(JellyfinClient& c, JellyActions& a, const QList<core::jelly::Item>& items, double at, QObject* parent = nullptr);

    const core::jelly::Item& item() const { return m_items.at(m_now); }
    QString page() const override { return QStringLiteral("jellyfin"); }
    QString id() const override { return item().id; }
    QString title() const override;
    QString beside() const override;
    QString about() const override { return item().overview; }
    bool isSound() const override;
    QPixmap cover(QSize px) override;
    QList<Act> acts() override;

    void begin(double at) override;
    void opened(VideoEngine& e) override;
    void report(const VideoEngine& e, bool now) override;
    void over(double at, bool finished) override;

    QList<Quality> qualities() const override;
    QString quality() const override { return m_quality; }
    void setQuality(const QString& id) override { m_quality = id; }
    bool hasOwnTracks() const override { return m_converted; }
    QList<Track> sounds() const override;
    QList<Track> subtitles() const override;
    bool setSound(int index) override;
    void setSubtitle(VideoEngine& e, int index) override;
    void soundChosen(int index) override;
    void subtitleChosen(int index) override;
    QList<VideoEngine::Chapter> chapters() const override { return m_chapters; }

    QList<Next> next() const override;
    bool goesOn() const override { return m_now + 1 < m_items.size(); }
    bool go(const QString& id) override;
    int openRequests() const override { return m_open; }

    static QByteArray question(const QString& user, const QString& quality, int sound, double at, const QString& source);   // what PlaybackInfo is asked

private:
    void ask(double at);
    void take(const QJsonObject& answer, double at);
    void takeItem(const core::jelly::Item& i);
    void askNext();
    void tell(const QString& path, double at, bool paused, const char* event = nullptr);
    QString subtitleAddress(const core::jelly::Stream& s) const;
    QString languageOf(int index) const;
    int like(const char* type, const QString& language) const;   // the first stream in this language; -1: none

    JellyfinClient& m_c;
    QPointer<JellyActions> m_do;
    QList<core::jelly::Item> m_items;
    qsizetype m_now = 0;
    double m_from = 0;
    int m_round = 0;                                          // counts what was asked: an answer that comes too late is let go
    QString m_source, m_session, m_quality;                   // Jellyfin's names for the file and for this playing of it
    QList<core::jelly::Stream> m_streams;
    QList<VideoEngine::Chapter> m_chapters;
    int m_sound = -1, m_subtitle = -1;                        // chosen: Jellyfin's numbers
    bool m_noSubtitle = false;                                // turned off by the user: Jellyfin's own choice doesn't count then
    QString m_soundWish, m_subtitleWish;                      // languages the user chose: for the next episodes too. "off": none
    bool m_converted = false, m_begun = false;
    int m_volume = 100, m_seconds = 0, m_open = 0;
    bool m_muted = false;
};
