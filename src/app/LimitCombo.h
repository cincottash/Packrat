// A speed limit, as a drop-down: No Limit, the usual speeds, and Other… for any other number. It counts in KiB a second
// (0: no limit) and says them in the unit chosen under View > Units: KB/s and MB/s, or Mbit/s.
#pragma once

#include <QComboBox>

#include <functional>

class LimitCombo : public QComboBox {
    Q_OBJECT
public:
    // title: of the small window behind Other… ("Download Limit"). wholeMBs: the limit is kept in whole MB/s.
    explicit LimitCombo(const QString& title, int kib, bool wholeMBs = false, QWidget* parent = nullptr);
    int value() const { return m_kib; }
    void setValue(int kib);
    void unitsChanged();
    static QString text(int kib, bool bits = false);       // "No Limit", "750 KB/s", "2 MB/s"; bits: "50 Mbit/s"
    // A number as people type it: "2.5" and "2,5" are the same, "1,000" is a thousand where the system writes it so. 0: none.
    static double typed(const QString& text);
    // Asks for a number (0: none was given). Tests put their own in its place.
    std::function<int(int now)> askOther;

signals:
    void picked(int kib);                                  // chosen by the user, and another one than before

protected:
    void wheelEvent(QWheelEvent* e) override;

private:
    void fill();
    bool inBits() const;
    int ask(int now);

    QString m_title;
    int m_kib;
    bool m_wholeMBs;
};
