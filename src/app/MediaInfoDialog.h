// Media Info…: everything that is inside a film or a sound file, in a window beside the app's own: its size and length, each
// track, and which devices play it as it is. What is known is shown at once; else the window waits for it. All of it can be
// copied as text.
#pragma once

#include "core/MediaInfo.h"

#include <QDialog>
#include <QString>

#include <functional>

class QEvent;
class QLabel;
class QPushButton;
class QTableWidget;
class QWidget;
class Tools;

class MediaInfoDialog : public QDialog {
    Q_OBJECT
public:
    MediaInfoDialog(const QString& name, QWidget* parent);
    void setWaiting(const QString& text = QStringLiteral("Reading what is in it…"));
    void setInfo(const core::media::Info& i);                  // one that couldn't be read says why
    void setProblem(const QString& why, const QString& button = {}, std::function<void()> pressed = {});
    // Convert…: only there when something can do it. why: it can't at the moment, and what to do about that.
    void setConvert(std::function<void()> f, const QString& why = {});
    QString asText() const;                                    // what Copy as Text copies
    bool isWaiting() const { return !m_shown && !m_failed; }
    QString message() const;                                   // tests: said in place of the tables; empty: they are there

    // A file of this PC, read with the ffprobe that came with ffmpeg; without one the download of ffmpeg is offered.
    static MediaInfoDialog* openLocal(const QString& path, Tools* tools, QWidget* parent);

protected:
    void changeEvent(QEvent* e) override;

private:
    void fill();
    void fitTables();
    void readLocal(const QString& path, Tools* tools);

    QString m_name;
    core::media::Info m_info;
    bool m_shown = false;                                      // m_info is in the tables
    bool m_failed = false;                                     // what is said is why it isn't
    QWidget* m_content;
    QWidget* m_facts;
    QTableWidget* m_tracks;
    QLabel* m_playsTitle;
    QTableWidget* m_plays;
    QWidget* m_instead;
    QLabel* m_message;
    QPushButton* m_action;
    QPushButton* m_copy;
    QPushButton* m_convert;
    QString m_noConvert;
    QLabel* m_said;
    std::function<void()> m_pressed, m_doConvert;
};
