// The Files page's details pane (Alt+P): the chosen item's picture, its name, what it is, the commands used most, its
// facts, and what is in it (a folder's first files, a text file's start). What it shows is fetched by the page; this
// only lays it out.
#pragma once

#include "core/MediaInfo.h"
#include "core/Ssh.h"

#include <QPair>
#include <QPixmap>
#include <QWidget>

class InsideList;
class MediaSections;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class ToolIcon;

class RemotePreview : public QWidget {
    Q_OBJECT
public:
    using Facts = QList<QPair<QString, QString>>;                  // "Size", "7.8 GB"
    explicit RemotePreview(QWidget* parent = nullptr);
    void setStrip(QWidget* strip);                                 // at its top: what the panel is moved by (SidePanels)
    void showMessage(const QString& text, const QString& title = {}, const QString& line = {});                         // nothing chosen, several chosen, ...
    void showItem(const core::RemoteEntry& e, const QString& name, const QStringList& chips, const Facts& facts);
    // After showItem, for a film or a sound file: its title, "Film, 56.9 GB" under it in place of its kind and size, and what is in
    // it once that is known (setMedia). picture: it has one, or it is on its way.
    void showPlayed(const QString& title, const QString& line, bool picture);
    void setMedia(const core::media::Info& i, const QString& line);
    bool showsMedia() const;                                       // tests
    void setImage(const QPixmap& img);                             // its picture
    void setText(const QString& text);                             // the start of a text file
    void addChip(const QString& text);                              // one more word in the line under the name
    void addFacts(const Facts& facts, int at = -1);                // more found later (a video's length, ...); at: before that one
    void setInside(const QList<core::RemoteEntry>& first, int more);   // a folder's first items, and how many more there are
    void setCommands(bool on);                                     // Open, Download, ...: there and working (not in the Trash)
    QString shownName() const { return m_nameText; }               // tests
    QString fact(const QString& label) const;                      // tests
    QStringList insideNames() const;                               // tests
    bool showsImage() const { return !m_image.isNull(); }
    bool showsText() const;
    void offerDownload();                                          // under a message about several items

signals:
    void openWanted();
    void downloadWanted();
    void moreWanted(const QPoint& globalPos);
    void mediaInfoWanted();
    void insideOpened(const QString& name);                        // a double click on a folder's item in "Inside"

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    void placePicture();
    void writeFacts();
    void signPlay();
    QScrollArea* m_area;   // all of it: in a low window it scrolls, so nothing is cut off
    QLabel* m_picture;
    QLabel* m_name;
    QLabel* m_line;                                                // "Film, 56.9 GB, 1:53:07"
    MediaSections* m_media;
    QLabel* m_factsTitle;
    QWidget* m_commands;
    QPushButton* m_open;
    QPushButton* m_download;
    QPushButton* m_mediaInfo;
    ToolIcon* m_more;
    QLabel* m_facts;
    QLabel* m_message;
    QLabel* m_insideTitle;
    InsideList* m_inside;
    QPlainTextEdit* m_text;
    QPixmap m_image;
    core::RemoteEntry m_entry;
    QString m_nameText;
    Facts m_factList;
    bool m_played = false, m_hasPicture = true;
};
