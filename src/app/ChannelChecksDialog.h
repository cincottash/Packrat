// Automatic Checks of Channels: when each YouTube channel is looked at by itself, and what happens with the new videos. Nothing
// changes before Save. The times are in core/CheckTimes.h; the YouTube page looks what is due.
#pragma once

#include "core/CheckTimes.h"
#include "core/Library.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class RuleCombo;
struct Settings;

class ChannelChecksDialog : public QDialog {
    Q_OBJECT
public:
    struct Row {
        QString id, name;
        core::times::Plan plan;
        core::NewVideos news = core::NewVideos::AsBefore;
        QDateTime last, since;
        int found = -1;
        bool changed = false;                      // the plan is another one than before
    };
    ChannelChecksDialog(const QList<core::Channel>& channels, const Settings& s, const QDateTime& now, QWidget* parent);
    const QList<Row>& rows() const { return m_rows; }

private:
    void build(int i, QWidget* list);
    void fillPlans(int i);
    void fillNews(int i);
    void planChosen(int i);

    const Settings& m_s;
    QDateTime m_now;
    QList<Row> m_rows;
    QList<RuleCombo*> m_plans, m_news;
    QList<QLabel*> m_lasts;
};

// Another time: how often, on which days, at what time.
class CheckTimeDialog : public QDialog {
    Q_OBJECT
public:
    CheckTimeDialog(const QString& channel, const core::times::Plan& start, QWidget* parent);
    core::times::Plan plan() const;

private:
    void planShown();

    QComboBox *m_how, *m_at, *m_hours;
    QLabel *m_atLabel, *m_daysLabel, *m_hoursLabel, *m_said;
    QWidget* m_daysRow;
    QList<QCheckBox*> m_days;
    QPushButton* m_ok;
};
