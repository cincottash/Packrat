// Automatic Downloads, the Torrents page's second tab: the feeds, the rules, the chosen rule, and what the feeds have, tried on
// it while it is typed. What is done about it is AutoDownloads' (AutoDownloads.h); here are the cards, the menus and the questions.
#pragma once

#include "AutoDownloads.h"
#include "core/AutoRules.h"

#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>

class CardBoard;
class LineList;
class ListTable;
class PathCombo;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSortFilterProxyModel;
class SteadyLines;
class TriedModel;
class TwoHalves;
struct Settings;
namespace pagetable {
class EmptyText;
}

class AutoTab : public QWidget {
    Q_OBJECT
public:
    AutoTab(Settings& s, AutoDownloads* a, QWidget* parent = nullptr);
    void applyLook();
    void resetView();
    void saveState();
    void focusSearch();
    void selectAll();
    void unitsChanged();
    void addCommands(QMenu* m);                              // at the end of Tools > Torrents
    void setDefaultFolder(const QString& folder);            // where Default Folder is, for its tip
    void showRule(const QString& id);
    QString ruleId() const { return m_rule; }

    void addFeed();
    void newRule(const std::optional<core::autodl::Rule>& like = std::nullopt);
    void turnOn(const QString& id);

signals:
    void changed();                                          // something to save
    void told(const QString& text, const QString& tone, const QString& action, std::function<void()> run);   // the page's bubble
    void failed(const QString& text);
    void whenReady(const QString& what, std::function<void()> then);   // the engine has to run first (asked)

private:
    void buildFeeds();
    void buildRules();
    void buildRule();
    void buildTried();
    QWidget* buildBottom();
    void refresh();                                          // all of it, from the book
    void fillFeeds();
    void fillRules();
    void fillForm();                                         // the chosen rule into the fields
    void fillLibrary();
    void tryRule();                                          // the list of entries
    void updateButtons();
    const core::autodl::Rule* rule() const;
    void edit(const std::function<void(core::autodl::Rule&)>& change);   // of the chosen rule
    void feedMenu(const QString& id, const QPoint& at);
    void ruleMenu(const QString& id, const QPoint& at);
    void entryMenu(const QPoint& at);
    void removeRule(const QString& id);
    void renameRule(const QString& id);
    void removeFeed(const QString& id);
    void download(const QStringList& items);
    void episodesChosen();
    void feedsChosen();
    void folderChosen();
    QStringList selected() const;
    void fitShow();
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;

    Settings& m_s;
    AutoDownloads* m_a;
    CardBoard* m_board;
    int m_labelWidth = 0;                                    // of the names in the RULE card
    QString m_rule;                                          // the chosen one
    bool m_filling = false;
    QTimer m_minute;                                         // the ages
    QString m_defaultFolder;

    LineList* m_feeds = nullptr;
    pagetable::EmptyText *m_noFeeds = nullptr, *m_noRules = nullptr, *m_noEntries = nullptr;
    QComboBox* m_every = nullptr;
    QPushButton* m_addFeed = nullptr;
    LineList* m_rules = nullptr;
    QComboBox* m_perDay = nullptr;
    TwoHalves* m_form = nullptr;
    QLineEdit *m_name = nullptr, *m_look = nullptr, *m_without = nullptr;
    QComboBox *m_quality = nullptr, *m_episodes = nullptr, *m_size = nullptr, *m_from = nullptr;
    PathCombo* m_saveTo = nullptr;
    QLabel* m_library = nullptr;
    SteadyLines* m_count = nullptr;
    QLabel* m_showLabel = nullptr;
    PathCombo* m_show = nullptr;
    ListTable* m_table = nullptr;
    TriedModel* m_model = nullptr;
    QSortFilterProxyModel* m_sort = nullptr;
    SteadyLines* m_state = nullptr;
    QPushButton *m_remove = nullptr, *m_turn = nullptr;
};
