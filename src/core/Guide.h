// The guide inside the app: articles that show how to set something up or solve a problem, step by step. The PC app's Guide
// page and the phone app's Guide screen both show it. Its texts are part of the program (resources/guide), so it works
// without the internet.
//
// contents.txt has the order. An article is one file, <id>.md:
//
//   title: Reach Your Server From Anywhere     name: a shorter one, for lists     info: a line under it on a card
//   intro: ...     minutes: 5     chips: Free     for: pc, phone
//
//   ## Before You Begin | ## Steps | ## If It Doesn't Work | ## Next Steps | ## any other heading
//   ### a step, or a question
//   Text with **a name on the screen**, `a command` and [a link](#article)      - an item of a list
//   command: something to run on the server          copy: something to type elsewhere
//   note: / tip: / important: a box                  open: a button that opens a page of the app
//   web: address | the button's text                 done: what the app can see by itself (the step then gets its tick)
//
// "pc:" or "phone:" before a line, a heading or a list's item: only there. Before a heading: all that belongs to it.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace core::guide {

enum class Device { Pc, Phone };

struct Block {
    enum Kind { Text, Bullet, Command, Copy, Note, Tip, Important, Open, Web };
    Kind kind = Text;
    QString text;                    // Open: the page's key. Web: the address
    QString label;                   // Web: the button's text
};
struct Part {                        // a step, or a question
    QString title;
    QString done;                    // what says that it's done; empty: only the user can say it
    QList<Block> blocks;
};
struct Section {
    enum Kind { Plain, Before, Steps, Trouble, Next };
    Kind kind = Plain;
    QString title;
    QList<Block> blocks;             // before its parts
    QList<Part> parts;               // Steps, Trouble
    QStringList links;               // Next: articles
};
struct Article {
    QString id, group, title, name, info, intro;
    int minutes = 1;
    bool pc = false, phone = false;  // which app it's about
    QStringList chips;
    QList<Block> blocks;             // before the first heading
    QList<Section> sections;
    const Section* steps() const;    // null: it has none
    int stepCount() const { return steps() ? int(steps()->parts.size()) : 0; }
};
struct Group {
    QString name, icon, info;
    QStringList articles;
};
struct Problem {
    QString article, part, text;     // part: a heading in it, or empty
};

struct Guide {
    QList<Article> articles;         // in the order of the contents
    QList<Group> groups;             // the first is Start Here, the last Solve a Problem
    QList<Problem> problems;
    const Article* find(const QString& id) const;
    QString forPage(const QString& page) const;   // the article about a page of the PC app; empty: none
    QStringList pages;               // "torrents=qbittorrent"
};

// Read once and kept.
const Guide& guide(Device d);
// From other texts (tests): contents, and what each id's file holds.
Guide read(const QString& contents, const std::function<QString(const QString& id)>& file, Device d);

struct Found {
    QString article, part;           // part: the heading the words are under, or empty
    QString title, text;             // the article's title, and a line with the words in it
};
QList<Found> search(const Guide& g, const QString& words);

// **bold**, `code` and links as the HTML that Qt's labels and Qt Quick's Text show. A link's address is "guide:<article>".
QString html(const QString& text, const QString& linkColor, const QString& codeColor);
QString plain(const QString& text);

// The drawings on the cards of Start Here, as SVG, 234 x 122: "server", "anywhere", "phone". Empty: there is none.
QByteArray drawing(const QString& id, bool dark);

}  // namespace core::guide
