// Qt (6.10) reads the screen's density when Android says that the display changed. The app's own resources often still have
// the old one then, and everything stays too big or too small after a change of the phone's resolution. This has it read
// again once they are new. It is in Qt's package because Qt's class is only visible there.
package org.qtproject.qt.android;

import android.app.Activity;

public final class ScreenScale {
    private ScreenScale() {}

    public static void readAgain(Activity a) {
        QtDisplayManager.updateScreenDensity(a);
    }
}
