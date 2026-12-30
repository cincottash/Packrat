// Where a film is seen: paints the engine's newest picture. Everything over it (the controls) is ordinary widgets.
#pragma once

#include <QImage>
#include <QPointer>
#include <QWidget>

class VideoEngine;

class VideoView : public QWidget {
    Q_OBJECT

public:
    explicit VideoView(QWidget* parent = nullptr);
    void setEngine(VideoEngine* engine);                      // one view at a time: it says how large the picture is
    void setPicture(const QImage& i);                         // shown while there is no film (pictures of the program)

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    void tellSize();
    QPointer<VideoEngine> m_engine;
    QImage m_still;
};
