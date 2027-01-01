// Jellyfin's pictures (posters, an episode's still) for the screens: "image://jellyfin/<corner's radius>/<count>/<which
// one, as PhoneJellyfin gives it>", filling the size they are shown in, with round corners. One that isn't there yet is
// fetched, and see-through until then: the count goes up when some have arrived, and it's asked for again.
#pragma once

#include <QPointer>
#include <QQuickImageProvider>

class PhoneJellyfin;

class JellyImages : public QQuickImageProvider {
public:
    // (Pixmaps: asked for on the app's own thread, where the client lives.)
    explicit JellyImages(PhoneJellyfin& from);
    ~JellyImages() override;
    QPixmap requestPixmap(const QString& id, QSize* size, const QSize& wanted) override;

private:
    QPointer<PhoneJellyfin> m_from;
};
