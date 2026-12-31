// What Go to Anything (Ctrl+K, GoBox.h) can find. A page that has something to offer is a GoSource beside being a Page, and says
// what in goEntries(); the window finds it by itself:
//
//     class JobsPage : public Page, public GoSource { ... void goEntries(QList<GoEntry>& to) const override; };
//
//     void JobsPage::goEntries(QList<GoEntry>& to) const
//     {
//         for (const Job& j : m_jobs) to << GoEntry{.group = GoEntry::Pages, .id = "job/" + j.id, .title = j.name, .detail = "Jobs", .icon = "tasks", .run = [this, id = j.id] { select(id); }};
//     }
//
// The pages' own are in GoSources.cpp.
#pragma once

#include <QList>
#include <QString>

#include <functional>

struct GoEntry {
    // In the order they are shown; the headings are in GoBox.cpp.
    enum Group { Pages, Commands, Servers, Containers, Films, Staging, Torrents, Folders, Channels, Videos, Settings, Guide, GroupCount };
    Group group = Pages;
    QString id;                         // always the same for the same thing: what was used last is kept by it
    QString title;                      // "Charade (1963)"
    QString detail = {};                // muted, beside it: "Jellyfin"
    QString also = {};                  // other words that find it; not shown
    QString icon = {};                  // FileIcons.h
    QString keys = {};                  // its shortcut: "Ctrl+M"
    QString whyNot = {};                // it can't be used now, and why, as a sentence: grey, with this instead of the detail
    int likely = 0;                     // 0 to 50: comes before others that fit as well
    bool chief = false;                  // comes before others that fit a little better too: the pages, before their tabs
    std::function<void()> run = {};     // Enter. The page it came from is shown first
    std::function<void()> inFiles = {}; // Ctrl+Enter: shown in Files, if it is something there
    QString page = {};                  // the page that is shown first; filled in for what a page gives
};

class GoSource {
public:
    virtual ~GoSource() = default;
    // Asked each time the box opens: only what is there already, nothing that takes time.
    virtual void goEntries(QList<GoEntry>& to) const = 0;
    virtual QString goMissing() const { return {}; }      // what it could offer and can't now, in a sentence: said when nothing is found
    // The box was opened: what isn't there yet can be asked for quietly, and goChanged() told when it has come.
    virtual void goOpened() {}
    std::function<void()> goChanged;    // the box's; empty while it is closed
};
