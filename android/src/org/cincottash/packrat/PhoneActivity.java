// The app's one activity: Qt's, which also passes on links that come while the app runs (Add to Phone's code, read by
// the phone's camera) and, on Android 9, the answer of the phone's own unlock screen.
package org.cincottash.packrat;

import android.content.Intent;
import android.content.res.Configuration;
import android.os.Build;
import android.os.Bundle;
import android.view.KeyEvent;

import org.qtproject.qt.android.ScreenScale;
import org.qtproject.qt.android.bindings.QtActivity;

public class PhoneActivity extends QtActivity {
    // With a real keyboard, Android puts a grey bar over the focused view. Qt has an invisible one where the typing box
    // was before the on-screen keyboard moved it, so the bar was in the wrong place; the app's own frame is enough.
    @Override
    public void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().getDecorView().getViewTreeObserver().addOnGlobalFocusChangeListener((before, now) -> {
            if (now != null) now.setDefaultFocusHighlightEnabled(false);
        });
    }

    // Back never goes to Qt as a key: an open dialog there swallows every key. From Android 13 on PhoneSystem's handler
    // answers it (the button at the bottom arrives here as well, and would count twice); before that this is all there is.
    // With the keyboard open, Android has already closed that instead.
    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        if (e.getKeyCode() != KeyEvent.KEYCODE_BACK) return super.dispatchKeyEvent(e);
        if (Build.VERSION.SDK_INT < 33 && e.getAction() == KeyEvent.ACTION_UP && !e.isCanceled()) PhoneSystem.backKey();
        return true;
    }

    // Back from another app's screen (the file picker): Android may still have that one's dark icons in the bars.
    @Override
    public void onWindowFocusChanged(boolean has) {
        super.onWindowFocusChanged(has);
        if (has) PhoneSystem.barsAgain(this);
    }

    // The phone's text size (also a quick setting, over the open app), its light or dark look, its resolution.
    @Override
    public void onConfigurationChanged(Configuration now) {
        super.onConfigurationChanged(now);
        ScreenScale.readAgain(this);
        PhoneSystem.configurationChanged();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        PhoneSystem.linkArrived(intent);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == PhoneSystem.UNLOCK_REQUEST) {
            PhoneSystem.unlockAnswered(result == RESULT_OK);
            return;
        }
        super.onActivityResult(request, result, data);
    }
}
