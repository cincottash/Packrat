// The server's pictures (Thumbs) for the screens: "image://thumbs/<corner's radius>/<count>/<the item's path, as base64>",
// filling the size they are shown in, with round corners. One that isn't there yet is fetched, and see-through until then:
// its count goes up when it has arrived, and it's asked for again.
#pragma once

#include <QPointer>
#include <QQuickImageProvider>

class Thumbs;

class ThumbImages : public QQuickImageProvider {
public:
    // (Pixmaps: asked for on the app's own thread, where Thumbs lives.)
    explicit ThumbImages(Thumbs& from);
    ~ThumbImages() override;
    QPixmap requestPixmap(const QString& id, QSize* size, const QSize& wanted) override;
    // Its middle, as large as it takes to fill this size, with round corners; see-through when there is none.
    static QPixmap rounded(const QPixmap& from, QSize size, double radius);

private:
    QPointer<Thumbs> m_from;
};
