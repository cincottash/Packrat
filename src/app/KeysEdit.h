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

protected:
    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->key() != Qt::Key_Escape || (e->modifiers() & ~Qt::KeypadModifier)) return QKeySequenceEdit::keyPressEvent(e);
        if (onEscape) onEscape();
        else e->ignore();
    }
};
