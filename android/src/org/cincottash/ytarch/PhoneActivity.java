// The app's one activity: Qt's, which also passes on links that come while the app runs (Add to Phone's code, read by
// the phone's camera) and, on Android 9, the answer of the phone's own unlock screen.
package org.cincottash.ytarch;

import android.content.Intent;
import android.content.res.Configuration;

import org.qtproject.qt.android.bindings.QtActivity;

public class PhoneActivity extends QtActivity {
    // The phone's text size (also a quick setting, over the open app), its light or dark look, its resolution.
    @Override
    public void onConfigurationChanged(Configuration now) {
        super.onConfigurationChanged(now);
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
