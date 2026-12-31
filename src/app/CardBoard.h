// Two columns of cards for a tab, or for a page with nothing else of its own: everything Cards gives a page (drag a card
// to another place or into the other column, padlocks, Lock Cards, Hide / Show, the edge between the columns), put
// together from a few calls. The places are kept in Settings::boardCards under the board's key.
#pragma once

#include "Cards.h"

#include <QSet>

class QScrollArea;

class CardBoard : public QWidget {
    Q_OBJECT
public:
    enum Side { Left, Right };
    CardBoard(Settings& s, const QString& key, QWidget* parent = nullptr);

    // A card at the end of its usual column. title: its name (upper case), also in the settings. label: for a title
    // that changes ("JELLYFIN" on the card DETAILS).
    QFrame* add(Side side, const QString& title, QVBoxLayout** body, QLabel** label = nullptr);
    QFrame* addPlain(Side side, const QString& title, QVBoxLayout** body);   // Cards::makePlain
    // After the last card. tall: the cards that share the spare height, the board's main one first.
    void finish(const QStringList& tall);
    void setCardShown(const QString& title, bool shown);   // a card with nothing to show; an empty side column goes too
    Cards* cards() const { return m_cards; }

signals:
    void changed();                                        // something to save

private:
    QFrame* put(Side side, const QString& title, QFrame* f);
    Settings& m_s;
    QString m_key;
    Cards* m_cards;
    QScrollArea* m_leftArea;
    QWidget *m_left, *m_right;
    CardStack *m_leftStack, *m_rightStack;
    QStringList m_titles[2];
    QHash<QString, QFrame*> m_frames;
    QSet<QString> m_away;                                  // hidden by the page
};
