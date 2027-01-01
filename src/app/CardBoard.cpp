#include "CardBoard.h"

#include "CardSnap.h"
#include "ScrollArea.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QScrollArea>

namespace {
QWidget* column(CardStack** stack)
{
    auto* w = new CardColumn;
    *stack = new CardStack(w);
    (*stack)->setContentsMargins(0, 0, 0, 0);
    (*stack)->setSpacing(gaps::kCards);
    return w;
}
}  // namespace

CardBoard::CardBoard(Settings& s, const QString& key, QWidget* parent) : QWidget(parent), m_s(s), m_key(key), m_cards(new Cards(s, key, this))
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(12);
    m_left = column(&m_leftStack);
    m_right = column(&m_rightStack);
    m_leftArea = new ScrollArea;
    m_leftArea->setWidget(m_left);
    m_leftArea->setWidgetResizable(true);
    m_leftArea->setFrameShape(QFrame::NoFrame);
    h->addWidget(m_leftArea, 0);
    h->addWidget(m_right, 1);
    connect(m_cards, &Cards::changed, this, &CardBoard::changed);
}

QFrame* CardBoard::add(Side side, const QString& title, QVBoxLayout** body, QLabel** label)
{
    return put(side, title, m_cards->make(title, body, label));
}

QFrame* CardBoard::addPlain(Side side, const QString& title, QVBoxLayout** body) { return put(side, title, m_cards->makePlain(title, body)); }

QFrame* CardBoard::put(Side side, const QString& title, QFrame* f)
{
    (side == Left ? m_leftStack : m_rightStack)->addWidget(f);
    m_titles[side] << title;
    m_frames.insert(title, f);
    return f;
}

void CardBoard::finish(const QStringList& tall)
{
    m_leftStack->addStretch(0);
    m_rightStack->addStretch(0);
    m_cards->setup(m_leftStack, m_left, m_leftArea, m_titles[Left], m_s.cardOrder(m_key, true),
                   m_rightStack, m_right, m_titles[Right], m_s.cardOrder(m_key, false), tall);
}

void CardBoard::setCardShown(const QString& title, bool shown)
{
    QFrame* f = m_frames.value(title);
    if (!f || shown != m_away.contains(title)) return;       // (not the frame's own state: a card in the hand is hidden too)
    if (shown) m_away.remove(title);
    else m_away.insert(title);
    m_cards->setCardShown(title, shown);
}
