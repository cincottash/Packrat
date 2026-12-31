// Staging's Choose Match window: which film or show a file is, looked up in IMDb's list or typed in, with the new name that
// comes of it always in view. For one file, or for several at once.
#pragma once

#include "StagingPage.h"

#include <QDialog>

#include <memory>
#include <optional>

namespace core { class ImdbIndex; }

class QCheckBox;
class QComboBox;
class QLabel;
namespace pagetable { class EmptyText; }
class QLineEdit;
class QListWidget;
class QPushButton;

class MatchDialog : public QDialog {
    Q_OBJECT
public:
    struct Ask {
        QList<StagingRow> rows;                  // the files chosen in the list
        QString db;                              // IMDb's title list
        bool imdbInFolders = true;
        bool onServer = false;                   // the files are on the server: its paths have "/"
        std::function<QString(const core::MediaMatch&)> newPath = {};   // what the first one is called then; empty: Jellyfin's usual folders
        int ofShow = 0;                          // how many files of the list are episodes of the same shows
        bool spread = false;                     // some of those have another match than the chosen ones
    };
    struct Answer {
        core::MediaMatch match;
        bool wholeShow = false;                  // for every episode of the show
        bool automatic = false;                  // Use Automatic Match: what was chosen by hand is forgotten
    };
    MatchDialog(const Ask& a, QWidget* parent);
    ~MatchDialog() override;
    static std::optional<Answer> ask(QWidget* parent, const Ask& a);
    Answer answer() const;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void find();                                 // the titles for what is in the search field
    void take(int row);                          // a title of the list into the fields
    void check();                                // the new name, or why there is none; and the button
    bool isShow() const;

    Ask m_ask;
    std::unique_ptr<core::ImdbIndex> m_idx;
    QComboBox* m_kind;
    QLineEdit *m_search, *m_title, *m_year, *m_id, *m_season, *m_episode;
    pagetable::EmptyText* m_none = nullptr;
    QLabel *m_seasonLabel, *m_episodeLabel, *m_name, *m_nameLabel;
    QLabel* m_wrong = nullptr;
    QListWidget* m_list;
    QCheckBox* m_whole;
    QPushButton* m_use;
    bool m_automatic = false;
};
