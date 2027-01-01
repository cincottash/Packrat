// The card of one pair on the Sync Folders tab: its two folders with an arrow between them, its rules, and how it stands
// beside its name. While files are copied, how far that is takes the place of the rules, so the card keeps its height.
#pragma once

#include "SyncFolders.h"

#include <QComboBox>
#include <QStyledItemDelegate>
#include <QWidget>

class PathField;
class CustomWhen;
class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;

// A drop-down whose open list has a tick at the entry in use, and beside each entry what it means.
class RuleCombo : public QComboBox {
    Q_OBJECT
public:
    static constexpr int kAboutRole = Qt::UserRole + 71;
    explicit RuleCombo(QWidget* parent = nullptr);
    void add(const QString& text, const QVariant& data, const QString& about = {}, const QString& icon = {});
    void setAllowed(int index, bool on, const QString& why = {});   // greyed in the list, with its reason as the tip
    void choose(const QVariant& data);                              // without a signal
    void applyLook();                                               // the icons in the theme's colors
    int leastWidth() const { return minimumSizeHint().width(); }

private:
    QStringList m_icons;
};

// How a pair stands, on the line of its name: a dot or a tick, and a few words, shortened where the card is narrow.
class PairStatus : public QWidget {
    Q_OBJECT
public:
    explicit PairStatus(QWidget* parent = nullptr);
    void say(const QString& text, const QString& tone);             // todo, busy, ok, warn, err, idle
    QString text() const { return m_text; }
    QString tone() const { return m_tone; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {24, sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_text, m_tone = QStringLiteral("idle");
};

class PairCard : public QWidget {
    Q_OBJECT
public:
    PairCard(SyncFolders* tab, const QString& id, QLabel* title);
    void show(const SyncPair& p, const SyncFolders::Now& n);        // everything on it
    void applyLook();
    QPushButton* compareButton() const { return m_compare; }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return arrange(w, false); }
    QSize sizeHint() const override { return {900, arrange(900, false)}; }
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    struct Rule {
        QLabel* name;
        RuleCombo* box;
        int wide;                                                   // as wide as it gets
        bool on = true;                                             // it matters for the pair's choice
    };
    int arrange(int width, bool really) const;                      // the places of its parts; its height
    void typed(bool pc);                                            // a folder was typed or chosen
    void choosePc();
    void chooseServer();
    void ruleChanged();

    SyncFolders* m_tab;
    const QString m_id;
    QLabel* m_title;
    PairStatus* m_status;
    QLabel *m_pcName, *m_serverName, *m_arrow, *m_pcIcon, *m_serverIcon;
    PathField *m_pc, *m_server;
    QPushButton *m_pcChoose, *m_serverChoose, *m_compare;
    QList<Rule> m_rules;                                            // How to Sync, Changed on Both Sides, When
    CustomWhen* m_custom;
    QLabel* m_about;                                                // what the choice means, in words
    QCheckBox* m_trash;
    QWidget* m_run;                                                 // in the rules' place while it works
    QLabel* m_doing;
    QLabel* m_far;
    QProgressBar* m_bar;
    QPushButton *m_pause, *m_stop;
    QLabel* m_problem;
    bool m_filling = false, m_working = false;
    syncpair::How m_how = syncpair::How::Same;
};
