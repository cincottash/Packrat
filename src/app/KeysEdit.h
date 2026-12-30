// A field that takes one key combination. Escape isn't one: it leaves the field, or closes the window it is in.
#pragma once

#include <QKeyEvent>
#include <QKeySequenceEdit>

#include <functional>

class KeysEdit : public QKeySequenceEdit {
public:
    explicit KeysEdit(const QKeySequence& keys) : QKeySequenceEdit(keys)
    {
        setMaximumSequenceLength(1);
        setClearButtonEnabled(true);
    }
    std::function<void()> onEscape;
    // A key goes down: the field empties itself before the new keys are in it (with Ctrl or Shift alone it stays empty for
    // as long as they are held). That isn't its clear button.
    bool typing() const { return m_typing; }

protected:
    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->key() != Qt::Key_Escape || (e->modifiers() & ~Qt::KeypadModifier)) {
            m_typing = true;
            QKeySequenceEdit::keyPressEvent(e);
            m_typing = false;
        } else if (onEscape) {
            onEscape();
        } else {
            e->ignore();
        }
    }

private:
    bool m_typing = false;
};
