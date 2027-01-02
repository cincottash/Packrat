// Storage Analyzer in the sidebar (Tools): what fills the drives of a server, and what of it can go. A strip of tabs at the top
// of the page, always there: Tree View and File View are SpacePage's, Storage Cleanup is RoomPage's. Each of the two keeps its
// server, its commands and its bottom bar; what the window asks of the page is asked of the one that is open.
#pragma once

#include "GoSource.h"
#include "Page.h"

class QStackedWidget;
class QTabBar;
class RoomPage;
class SpacePage;
struct Settings;

class StoragePage : public Page, public GoSource {
    Q_OBJECT
public:
    enum Tab { TreeView, FileView, Cleanup };
    StoragePage(Settings& s, SpacePage* space, RoomPage* room, QWidget* parent = nullptr);   // both become its own

    SpacePage* space() const { return m_space; }
    RoomPage* room() const { return m_room; }
    int tab() const;
    void showTab(int tab);

    QString key() const override;
    QString title() const override;
    QMenu* toolsMenu() override;                              // Tools > Storage Analyzer, with Storage Cleanup in it
    QList<Page*> parts() const override;
    Page* partSeen() const override;
    bool showPart(const QString& key) override;
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override { return partSeen()->statusText(); }
    QString statusTone() const override { return partSeen()->statusTone(); }
    bool activityShown() const override { return false; }
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void saveState() override;
    void unitsChanged() override;
    void focusSearch() override { partSeen()->focusSearch(); }
    void takeKeyboard() override { partSeen()->takeKeyboard(); }
    void selectAll() override { partSeen()->selectAll(); }
    QList<Doing> doing() const override;
    QStringList serversAtWork() const override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void log(const QString& text, bool detailed = false) override { partSeen()->log(text, detailed); }

private:
    SpacePage* m_space;
    RoomPage* m_room;
    QTabBar* m_bar;
    QStackedWidget* m_stack;
};
