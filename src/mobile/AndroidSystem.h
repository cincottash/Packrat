// What the phone app needs from Android itself (the Java side is in android/src). On a PC, where the app can be built
// to look at its screens, these do nothing or answer "not here".
#pragma once

#include <QByteArray>
#include <QImage>
#include <QMargins>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <functional>

namespace android_system {

// Called once, before anything else here: the native methods the Java classes call.
void setUp();

// The room the status bar, the navigation bar and the camera take, and the keyboard's height above the bottom edge, in
// device-independent pixels: given to `changed` now and whenever they change, on the app's thread.
struct Insets {
    QMargins bars;
    int keyboard = 0;
};
void watchInsets(std::function<void(Insets)> changed);
void askForInsets();                                   // read again (the phone was turned, the resolution changed)

double fontScale();                                    // the phone's own text size setting; 1: normal
void setLightSystemBars(bool light);                   // dark icons in the bars on a light theme
void keepScreenOn(bool on);
void showToast(const QString& text);
bool showsWhatWasCopied();                             // Android 13 and newer say it themselves, in a bubble of their own

// The Back button (and gesture).
void onBack(std::function<void()> back);
void leaveApp();                                       // to the phone's home screen; the app goes on in the background

// Secrets, locked with a key that never leaves Android's key store. Empty: it failed.
QByteArray seal(const QByteArray& plain);
QByteArray unseal(const QByteArray& sealed);

// A file chosen in Android's file picker may be read from then on, also after the app was ended (Qt asks for that). This
// gives it back, when the file isn't needed any more; and, at the start, for all files but these.
void letGoOfFile(const QString& address);
void letGoOfFilesBut(const QStringList& needed);

// Android's own word on whether this app has a network now (on a PC: no).
bool hasNetwork();

// The phone's own unlock (fingerprint, face or PIN).
bool hasScreenLock();
void askToUnlock(const QString& title, const QString& text, std::function<void(bool)> done);

// Tailscale's official app.
bool tailscaleInstalled();
void tailscaleTurn(bool on);                           // asks the app to connect or disconnect
void openTailscale();                                  // the app, or its page in the store when it isn't installed

// The QR code the PC app shows (Add to Phone), read by Google's scanner: it needs no camera permission.
void scanCode(std::function<void(const QString& code, const QString& error)> done);

// A link the app was started with ("packrat://server?..."), once; and links that come while it runs.
QString startLink();
void onLink(std::function<void(const QString&)> link);

// Scrolling screenshots (ScrollShot.h): where the list of the open screen is, how long all of it is and how far it's
// scrolled, all in the window's own pixels (an empty area: nothing scrolls); and what Android asks of it.
void setScrollArea(const QRect& area, int whole, int at);
struct ScrollPieces {
    std::function<void()> begin;
    std::function<void(int top, int bottom, std::function<void(const QImage& picture, int top, int bottom)> done)> piece;
    std::function<void()> end;
};
void onScrollPieces(ScrollPieces answers);

// Staying connected while another app is in front (StayConnected.java): what there is to keep, and what its notification
// says. Android then doesn't cut the app's connections. On a PC it can't be done, but for the tests (YTA_STAY).
struct Stay {
    bool on = false;
    QString title, text;
    int percent = -1;                                  // of a transfer; below 0: none, or not known
    bool busy = false;                                 // a transfer: the phone stays awake for it
};
bool canStay();
void stay(const Stay& s);
Stay stayForTests();                                   // the last one, on a PC
void endStayForTests();
void onStayEnded(std::function<void()> ended);         // Disconnect was tapped in the notification
// Try versions of December 2026 looked at the servers every 15 minutes, by a timetable of Android's that goes on without
// the app. Nothing does that any more: a phone that had one of them loses its job, once. Can go after 2027.
void endAlerts();
bool alertsEndedForTests();                            // on a PC: that it was called

bool mayNotify();
void askToNotify(bool page);                           // page: it was refused before, so Android's page of the app's notifications

// The phone's text size, its light or dark look or its resolution was changed while the app is open.
void onConfiguration(std::function<void()> changed);

}  // namespace android_system
