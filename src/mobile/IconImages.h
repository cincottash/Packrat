// The app's line icons as pictures, painted at the size they are shown in: "image://icons/<name>/<color>" or
// "image://icons/<name>/<color>/filled", the color as rrggbb or aarrggbb. Pictures, not Qt Quick shapes: those need
// more of the graphics chip than every phone's driver gets right (on Android 9's test phone they were missing).
#pragma once

#include <QQuickImageProvider>

class IconImages : public QQuickImageProvider {
public:
    IconImages() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& wanted) override;
};
