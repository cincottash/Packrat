// The Guide page (System > Guide): how to set things up and what to do when something doesn't work. Its first view asks
// what you want to do; an article has steps that get their tick by themselves where the app can see that they're done.
// The texts: core/Guide.h. Everything is part of the app: nothing here needs the internet.
#pragma once

#include "Page.h"
#include "Settings.h"
#include "core/Guide.h"

#include <QHash>
#include <QTimer>
#include <functional>

class GuideButton;
class QLabel;
class QListWidget;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class SearchBox;

class GuidePage : public Page {
    Q_OBJECT
public:
    explicit GuidePage(Settings& s, QWidget* parent = nullptr);

    QString key() const override { return QStringLiteral("guide"); }
    QString title() const override { return QStringLiteral("Guide"); }
    QMenu* toolsMenu() override { return m_menu; }
    bool activityShown() const override { return false; }
    void applyLook() override;
    void focusSearch() override;
    void log(const QString&, bool = false) override {}

    void showHome();
    void showArticle(const QString& id, const QString& part = QString());   // part: a heading in it to begin at
    void showFor(const QString& page);                                      // what's about this page of the app; else the first view
    void goBack();
    QString article() const { return m_article; }                           // empty: the first view

    // What the app can see by itself. For a step's `done` name: empty, or a line about it ("This computer is **desk**.").
    void setState(std::function<QString(const QString& name)> state) { m_state = std::move(state); }
    void look();                                                            // asks again; what changed is shown
    int stepsDone(const core::guide::Article& a) const;

signals:
    void pageWanted(const QString& key);
    void consoleWanted(const QString& command);                             // typed in there, for the user to press Enter

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;

private:
    struct Place {
        QString article;
        int scroll = 0;
    };
    void buildHome();
    void arrangeHome();
    void fillHome();
    void buildReader();
    void fillReader(const QString& part, int scroll = -1);
    void fillContents();
    void addBlocks(QVBoxLayout* to, const QList<core::guide::Block>& blocks, bool now);
    QLabel* words(const QString& text, const char* name = "guideText");
    void showResults(const QString& text, QVBoxLayout* to, bool wide);
    void go(const QString& link);
    void remember();
    void placeToc();
    void markHere();
    bool isTicked(const core::guide::Article& a, const core::guide::Part& p) const;
    QString stateOf(const core::guide::Part& p) const;
    void tick(const core::guide::Article& a, const core::guide::Part& p, bool on);

    Settings& m_s;
    const core::guide::Guide& m_guide;
    QMenu* m_menu;
    std::function<QString(const QString&)> m_state;
    QHash<QString, QString> m_known;               // the states as shown
    QTimer m_lookAgain;
    QStackedWidget* m_stack;
    QString m_article;
    QList<Place> m_before;                         // for Back
    qint64 m_filledFor = 0;                        // the window's colors the article was made with
    QStringList m_unfolded;                        // steps that are done but shown whole

    // The first view
    QScrollArea* m_home;
    QWidget* m_homeIn;
    QLabel *m_question, *m_startHead, *m_topicsHead, *m_problemsHead, *m_offline;
    SearchBox* m_homeSearch;
    QList<GuideButton*> m_cards, m_topics, m_problems;
    QWidget* m_homeResults;
    QVBoxLayout* m_homeResultsIn;

    // An article
    QWidget *m_side, *m_reader;
    SearchBox* m_sideSearch;
    QListWidget* m_contents;
    QScrollArea *m_sideResults, *m_scroll;
    QVBoxLayout* m_sideResultsIn;
    QWidget* m_page = nullptr;
    QWidget* m_toc;
    QVBoxLayout* m_tocIn;
    QHash<QString, QWidget*> m_heads;              // by heading
    QList<QPair<GuideButton*, QWidget*>> m_tocLines;
};
