// The line under a film: how far it is, how far it's read ahead, where its chapters begin. Pressed or dragged it goes to
// another place, and over the pointer it says which. The volume is the same, shorter.
#pragma once

#include <QWidget>

#include <functional>

class SeekLine : public QWidget {
    Q_OBJECT
public:
    explicit SeekLine(QWidget* parent = nullptr);
    void setShare(double share);                              // 0 to 1
    double share() const { return m_share; }
    void setAhead(double share);
    void setMarks(const QList<double>& marks);
    const QList<double>& marks() const { return m_marks; }
    void setFade(double fade);
    void setQuiet(bool on);                                   // no place over it for the words: they are its tooltip
    void setThin(bool on);                                    // only the line, at the lower edge, and not to be pressed
    bool isHeld() const { return m_held; }
    std::function<QString(double share)> words;

signals:
    void wanted(double share, bool done);                     // done: let go

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;

private:
    double shareAt(double x) const;
    QRectF line() const;
    double m_share = 0, m_ahead = 0, m_fade = 1, m_over = -1;
    QList<double> m_marks;
    bool m_quiet = false, m_thin = false, m_held = false;
};
