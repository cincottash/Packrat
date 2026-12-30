// Files and folders dragged in from the file manager and let go over a page. The page takes whatever comes, so that it can
// answer: what fits is used, and for the rest a sentence says where it belongs. To the program they come from it is always
// a copy, so nothing is ever moved or deleted by a drop.
#pragma once

#include <QDropEvent>
#include <QMimeData>
#include <QPainter>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <functional>

class FileDrop : public QObject {
public:
    // What would take them there (page coordinates): it gets a frame while they are over it; an empty rectangle: nothing.
    using Place = std::function<QRect(const QPoint& at, const QStringList& paths)>;
    using Let = std::function<void(const QPoint& at, const QStringList& paths)>;

    FileDrop(QWidget* page, Place place, Let let) : QObject(page), m_page(page), m_place(std::move(place)), m_let(std::move(let))
    {
        m_frame = new Frame(page);
        page->setAcceptDrops(true);
        page->installEventFilter(this);
    }

    // The files and folders of this computer in what is dragged.
    static QStringList pathsIn(const QMimeData* m)
    {
        QStringList out;
        for (const QUrl& u : m->urls())
            if (u.isLocalFile() && !u.toLocalFile().isEmpty()) out << u.toLocalFile();
        return out;
    }
    // A widget's place on the page, as far as it is in view there; empty: it isn't.
    static QRect on(const QWidget* page, const QWidget* w)
    {
        if (!w || !w->isVisible()) return {};
        QRect r = w->rect();
        for (const QWidget* p = w; p != page && p->parentWidget(); p = p->parentWidget()) {
            r.translate(p->pos());
            r = r.intersected(p->parentWidget()->rect());
        }
        return r;
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        switch (e->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove:
        case QEvent::Drop: {
            auto* d = static_cast<QDropEvent*>(e);
            const QStringList paths = pathsIn(d->mimeData());
            if (paths.isEmpty() || !d->possibleActions().testFlag(Qt::CopyAction)) break;
            d->setDropAction(Qt::CopyAction);
            d->accept();
            const QPoint at = d->position().toPoint();
            if (e->type() == QEvent::Drop) {
                m_frame->hide();
                // Afterwards: the program they come from waits until this returns, and a question may come first.
                QTimer::singleShot(0, m_page, [this, at, paths] { m_let(at, paths); });
            } else {
                m_frame->put(m_place(at, paths));
            }
            return true;
        }
        case QEvent::DragLeave: m_frame->hide(); break;
        default: break;
        }
        return QObject::eventFilter(o, e);
    }

private:
    class Frame : public QWidget {
    public:
        explicit Frame(QWidget* page) : QWidget(page)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
            hide();
        }
        void put(const QRect& r)
        {
            if (r.isEmpty()) return hide();
            setGeometry(r);
            raise();
            show();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            QColor c = palette().color(QPalette::Highlight);
            QPen pen(c, 1.6, Qt::DashLine, Qt::RoundCap);
            pen.setDashPattern({4, 4});
            p.setPen(pen);
            c.setAlphaF(0.10f);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
        }
    };

    QWidget* m_page;
    Frame* m_frame;
    Place m_place;
    Let m_let;
};
