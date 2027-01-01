// Media Inspection: what Convert… shows. The window with each file as it is and as it will be, how hard the server may work on it
// and how long that takes; and the strip above the cards with what is being converted right now.
#pragma once

#include "ConvertJobs.h"
#include "Settings.h"
#include "TailscaleDialogs.h"
#include "core/Convert.h"
#include "core/LibraryCheck.h"

#include <QFrame>
#include <QHash>
#include <QList>
#include <QPaintEvent>
#include <QPointer>
#include <QResizeEvent>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QWidget>

class ElideLabel;
class ListTable;
class QComboBox;
class QGridLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class QStandardItemModel;

namespace librarycheck {

// "House on Haunted Hill (1959)": the file's name without its ending.
QString filmTitle(const QString& path);

// A sentence that matters, in a frame of its color with a sign.
class NoteBox : public QFrame {
public:
    NoteBox();
    void say(const QString& text, const QString& tone = QStringLiteral("ok"), const QString& sign = QStringLiteral("shield"));
    QString text() const;
    QString tone() const { return m_tone; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QLabel *m_sign, *m_text;
    QString m_tone;
};

class ConvertDialog : public AskDialog {
    Q_OBJECT
public:
    ConvertDialog(ConvertJobs& jobs, JellyfinClient* jelly, Settings& s, const QList<core::check::Finding>& l, QWidget* parent);
    // Pictures: with these answers instead of a server's.
    void showSample(const core::convert::Host& h, const QList<core::convert::Probe>& l, double speed);
    QList<ConvertJobs::Order> orders() const;                       // what will be converted
    const core::convert::Host& host() const { return m_host; }
    core::convert::Load load() const;
    QComboBox* loadBox() const { return m_load; }
    NoteBox* note() const { return m_note; }
    QString timeLine() const;                                       // "About 18 min, 412 GB are free"
    QString value(const QString& fact, bool after) const;           // of the one film

private:
    struct One {
        core::check::Finding of;
        core::convert::Probe probe;
        core::convert::Plan plan;
        bool asked = false;
    };
    void askHost();
    void needTool();                                                // there is no ffmpeg: what to do about it
    void askNext();
    void took(int i, const core::convert::Probe& p, const QString& problem);
    void allAsked();
    void showFacts();
    void showRow(int i);
    void showState();
    void measure();
    void lookWhoWatches();

    ConvertJobs& m_jobs;
    QPointer<JellyfinClient> m_jelly;
    Settings& m_s;
    QList<One> m_all;
    core::convert::Host m_host;
    QHash<int, double> m_speeds;                                    // by the load: of the film that was tried
    bool m_measuring = false, m_sample = false, m_watched = false, m_ready = false;
    double m_sampleSpeed = 0;
    QString m_problem;

    QWidget* m_main;                                                // all of it, but for the page about ffmpeg
    QGridLayout* m_grid = nullptr;
    QLabel* m_notes = nullptr;
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    QComboBox* m_load;
    QLabel *m_time, *m_foot;
    NoteBox* m_note;
    QTimer m_soon;
};

// What is being converted, above the cards: how far it is, Pause and Stop; and below it what didn't work, until it is closed.
class ConvertStrip : public QWidget {
    Q_OBJECT
public:
    explicit ConvertStrip(ConvertJobs& jobs, QWidget* parent = nullptr);
    void refresh();
    void setShown(bool on);                                         // off: a place that needs the room
    void dismissFailed();
    QList<core::convert::State> failed() const;
    QPushButton* pauseButton() const { return m_pause; }
    QPushButton* stopButton() const { return m_stop; }
    QPushButton* waitingButton() const { return m_waiting; }
    QPushButton* whyButton() const { return m_why; }
    QString title() const;
    QString about() const;
    QString failedText() const;

signals:
    void whyWanted(const QList<core::convert::State>& l);           // of several that failed
    void problem(const QString& text);
    void stopWanted(const core::convert::State& s);
    void wentAway();                                                // hidden, or shown

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void press();
    void showWaiting();

    ConvertJobs& m_jobs;
    QFrame *m_now, *m_bad;
    ElideLabel *m_title, *m_about;
    QProgressBar* m_bar;
    QPushButton *m_waiting, *m_pause, *m_stop;
    QLabel *m_badTitle, *m_badWhy;
    QPushButton *m_why, *m_close;
    QSet<QString> m_closed;
    bool m_asking = false, m_shown = true;
};

}  // namespace librarycheck
