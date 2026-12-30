#include "VideoTable.h"

#include <QKeyEvent>

void VideoTable::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Space && e->modifiers() == Qt::NoModifier) {
        emit toggleRequested();
        e->accept();
        return;
    }
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && e->modifiers() == Qt::NoModifier && currentIndex().isValid()) {
        emit openRequested();
        e->accept();
        return;
    }
    ListTable::keyPressEvent(e);
}
