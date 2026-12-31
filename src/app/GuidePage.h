// The Guide page (System > Guide): how to set things up and what to do when something doesn't work. Its first view asks
// what you want to do; an article has steps that get their tick by themselves where the app can see that they're done.
// The texts: core/Guide.h. Everything is part of the app: nothing here needs the internet.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/Guide.h"

#include <QHash>
#include <QTimer>
#include <functional>

class GuideButton;
class QFrame;
class QLabel;
class QListWidget;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class SearchBox;
class ToolIcon;

class GuidePage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit GuidePage(Settings& s, QWidget* parent = nullptr);

    QString key() const override { return QStringLiteral("guide"); }
    QString title() const override { return QStringLiteral("Guide"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    bool activityShown() const override { return false; }
    void applyLook() override;
    void focusSearch() override;
    void log(const QString&, bool = false) override {}

    void showHome();
    void showArticle(const QString& id, const QString& part = QString());   // part: a heading in it to begin at
    void showFor(const QString& page);                                      // what's about this page of the app; else the first view
    void goBack();
    void goForward();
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
    bool eventFilter(QObject* o, QEvent* e) override;    // the search fields: Up, Down and Enter are the results'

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
    static QList<GuideButton*> results(const QVBoxLayout* in);
    void openResult(const QVBoxLayout* in);
    void go(const QString& link);
    Place here() const;
    void remember();
    void step(QList<Place>& from, QList<Place>& to);
    void updateArrows();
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
    QList<Place> m_before, m_after;                // for Back and Forward
    qint64 m_filledFor = 0;                        // the window's colors the article was made with
    QStringList m_unfolded;                        // steps that are done but shown whole

    // The first view
    QScrollArea* m_home;
    QWidget* m_homeIn;
    QLabel *m_question, *m_startHead, *m_topicsHead, *m_problemsHead;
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
    QFrame* m_bar;                                 // above the article, always in view: back, forward, where one is
    ToolIcon *m_backButton, *m_forwardButton;
    QLabel* m_crumb;
    QWidget* m_page = nullptr;
    QWidget* m_toc;
    QVBoxLayout* m_tocIn;
    QHash<QString, QWidget*> m_heads;              // by heading
    QList<QPair<GuideButton*, QWidget*>> m_tocLines;
    int m_tocClicked = -1, m_tocAt = 0;            // the line clicked, as long as the page stays where that took it
};
