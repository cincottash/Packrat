// Everything the app asks of Android (called from src/mobile/AndroidSystem.cpp, on Qt's thread; anything that touches
// the window goes on to Android's main thread). The native methods answer on Android's main thread.
package org.cincottash.packrat;

import android.app.Activity;
import android.app.Application;
import android.app.KeyguardManager;
import android.app.NotificationManager;
import android.app.job.JobScheduler;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Insets;
import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.BiometricPrompt;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Toast;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import com.google.mlkit.vision.barcode.common.Barcode;
import com.google.mlkit.vision.codescanner.GmsBarcodeScanner;
import com.google.mlkit.vision.codescanner.GmsBarcodeScannerOptions;
import com.google.mlkit.vision.codescanner.GmsBarcodeScanning;

import org.qtproject.qt.android.InPlaceTyping;

import java.util.WeakHashMap;

public class PhoneSystem {
    static final int UNLOCK_REQUEST = 7301;
    private static final String TAG = "Packrat";
    private static final String TAILSCALE = "com.tailscale.ipn";

    private static native void insets(int left, int top, int right, int bottom, int keyboard);
    private static native void back();
    private static native void unlocked(boolean ok);
    private static native void scanned(String code, String error);
    private static native void link(String link);
    private static native void configuration();

    private static final WeakHashMap<Activity, Object> known = new WeakHashMap<>();
    private static boolean watching = false;       // from then on the native methods are there

    // The activity gets the Back handler and the insets listener. Android makes a new activity while the app keeps
    // running when some settings change (the screen's resolution, for one): every new one gets them too.
    public static void install(final Activity activity) {
        activity.runOnUiThread(() -> {
            prepare(activity);
            if (watching) return;
            watching = true;
            activity.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
                @Override public void onActivityCreated(Activity a, Bundle b) { prepare(a); }
                @Override public void onActivityStarted(Activity a) {
                    prepare(a);
                    if (a instanceof PhoneActivity) StayConnected.back();
                }
                @Override public void onActivityResumed(Activity a) { prepare(a); }
                @Override public void onActivityPaused(Activity a) {}
                @Override public void onActivityStopped(Activity a) {
                    if (a instanceof PhoneActivity) StayConnected.left(a);   // another app is in front, or the screen is off
                }
                @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
                @Override public void onActivityDestroyed(Activity a) { known.remove(a); }
            });
        });
    }

    static void backKey() {
        if (watching) back();
    }

    private static void prepare(Activity a) {
        if (!(a instanceof PhoneActivity) || known.containsKey(a)) return;   // not the scanner's or the file picker's
        Object callback = Boolean.TRUE;
        if (Build.VERSION.SDK_INT >= 33) {
            // Android 13 and later: Back closes the app unless it has a handler of its own.
            OnBackInvokedCallback cb = () -> back();
            a.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, cb);
            callback = cb;
        }
        known.put(a, callback);
        // Not on the window's outermost view: a view has room for one such listener, and there Qt (since 6.10) has its own,
        // which tells it that the keyboard is open.
        View content = a.findViewById(android.R.id.content);
        content.setOnApplyWindowInsetsListener((v, in) -> {
            WindowInsets whole = v.getRootWindowInsets();
            report(whole != null ? whole : in);
            return v.onApplyWindowInsets(in);
        });
        content.requestApplyInsets();
        ScrollArea.place(a);
    }

    public static void scrollArea(Activity a, int left, int top, int width, int height, int whole, int at) {
        ScrollArea.set(a, left, top, width, height, whole, at);
    }

    // From Android 15 on, apps are drawn under the status and navigation bars, and the keyboard covers the window
    // instead of making it smaller. Before that the system does both itself.
    private static void report(WindowInsets in) {
        if (Build.VERSION.SDK_INT < 35) {
            insets(0, 0, 0, 0, 0);
            return;
        }
        Insets bars = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
        Insets keyboard = in.getInsets(WindowInsets.Type.ime());
        insets(bars.left, bars.top, bars.right, bars.bottom, in.isVisible(WindowInsets.Type.ime()) ? keyboard.bottom : 0);
    }

    public static void askForInsets(final Activity a) {
        a.runOnUiThread(() -> {
            InPlaceTyping.install(a.getWindow().getDecorView());
            WindowInsets in = a.getWindow().getDecorView().getRootWindowInsets();
            if (in != null) report(in);
        });
    }

    public static float fontScale(Activity a) {
        return a.getResources().getConfiguration().fontScale;
    }

    private static Boolean barsLight;      // the last wish; null: none yet

    static void barsAgain(Activity a) {
        if (barsLight != null) lightBars(a, barsLight);
    }

    public static void lightBars(final Activity a, final boolean light) {
        a.runOnUiThread(() -> {
            barsLight = light;
            if (Build.VERSION.SDK_INT < 30) {
                View v = a.getWindow().getDecorView();
                int icons = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                int now = v.getSystemUiVisibility();
                v.setSystemUiVisibility(light ? now | icons : now & ~icons);
                return;
            }
            WindowInsetsController c = a.getWindow().getInsetsController();
            int both = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            if (c != null) c.setSystemBarsAppearance(light ? both : 0, both);
        });
    }

    public static void keepScreenOn(final Activity a, final boolean on) {
        a.runOnUiThread(() -> {
            Window w = a.getWindow();
            if (on) w.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            else w.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        });
    }

    public static void toast(final Activity a, final String text) {
        a.runOnUiThread(() -> Toast.makeText(a, text, Toast.LENGTH_SHORT).show());
    }

    public static void leave(final Activity a) {
        a.runOnUiThread(() -> a.moveTaskToBack(true));
    }

    // ---- The phone's own unlock ----

    public static boolean hasScreenLock(Activity a) {
        KeyguardManager k = (KeyguardManager) a.getSystemService(Context.KEYGUARD_SERVICE);
        return k != null && k.isDeviceSecure();
    }

    public static void askToUnlock(final Activity a, final String title, final String text) {
        a.runOnUiThread(() -> {
            if (Build.VERSION.SDK_INT < 30) {
                KeyguardManager k = (KeyguardManager) a.getSystemService(Context.KEYGUARD_SERVICE);
                Intent i = k == null ? null : k.createConfirmDeviceCredentialIntent(title, text);
                if (i == null) unlocked(false);
                else a.startActivityForResult(i, UNLOCK_REQUEST);
                return;
            }
            BiometricPrompt prompt = new BiometricPrompt.Builder(a).setTitle(title).setSubtitle(text)
                .setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_WEAK | BiometricManager.Authenticators.DEVICE_CREDENTIAL)
                .build();
            prompt.authenticate(new CancellationSignal(), a.getMainExecutor(), new BiometricPrompt.AuthenticationCallback() {
                @Override public void onAuthenticationSucceeded(BiometricPrompt.AuthenticationResult r) { unlocked(true); }
                @Override public void onAuthenticationError(int code, CharSequence message) { unlocked(false); }
            });
        });
    }

    static void unlockAnswered(boolean ok) { unlocked(ok); }

    // ---- Tailscale's app ----

    public static boolean tailscaleInstalled(Activity a) {
        try {
            a.getPackageManager().getPackageInfo(TAILSCALE, 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    // Tailscale's own way for other apps to switch it (its Tasker support): an activity in newer versions, a broadcast
    // in all of them. Its app has to be signed in and allowed to be a VPN already.
    public static void tailscaleTurn(final Activity a, final boolean on) {
        final String action = TAILSCALE + (on ? ".CONNECT_VPN" : ".DISCONNECT_VPN");
        a.runOnUiThread(() -> {
            try {
                Intent open = new Intent(action).setClassName(TAILSCALE, TAILSCALE + ".AutomationActivity")
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION);
                if (a.getPackageManager().resolveActivity(open, 0) != null) {
                    a.startActivity(open);
                    return;
                }
            } catch (RuntimeException e) {
                Log.w(TAG, "Tailscale's activity: " + e);
            }
            a.sendBroadcast(new Intent(action).setClassName(TAILSCALE, TAILSCALE + ".IPNReceiver"));
        });
    }

    public static void openTailscale(final Activity a) {
        a.runOnUiThread(() -> {
            Intent i = a.getPackageManager().getLaunchIntentForPackage(TAILSCALE);
            try {
                if (i == null) i = new Intent(Intent.ACTION_VIEW, Uri.parse("market://details?id=" + TAILSCALE));
                a.startActivity(i);
            } catch (RuntimeException e) {
                try {
                    a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://play.google.com/store/apps/details?id=" + TAILSCALE)));
                } catch (RuntimeException none) {
                    Toast.makeText(a, "No app here can open the Play Store.", Toast.LENGTH_LONG).show();
                }
            }
        });
    }

    // ---- The code from the PC ----

    public static void scan(final Activity a) {
        a.runOnUiThread(() -> {
            try {
                GmsBarcodeScanner scanner = GmsBarcodeScanning.getClient(a,
                    new GmsBarcodeScannerOptions.Builder().setBarcodeFormats(Barcode.FORMAT_QR_CODE).enableAutoZoom().build());
                scanner.startScan()
                    .addOnSuccessListener(code -> scanned(code.getRawValue() == null ? "" : code.getRawValue(), ""))
                    .addOnCanceledListener(() -> scanned("", ""))
                    .addOnFailureListener(e -> scanned("", e.getMessage() == null ? e.toString() : e.getMessage()));
            } catch (RuntimeException e) {
                scanned("", e.getMessage() == null ? e.toString() : e.getMessage());
            }
        });
    }

    private static String linkOf(Intent i) {
        return i == null || !Intent.ACTION_VIEW.equals(i.getAction()) || i.getDataString() == null ? "" : i.getDataString();
    }

    // Job 2 was the look for alerts every 15 minutes of the try versions of December 2026, "alerts" the channel of its
    // notifications (they go with it). Android keeps both when the app is updated. Can go after 2027.
    public static void endAlerts(Context c) {
        JobScheduler jobs = c.getSystemService(JobScheduler.class);
        if (jobs != null) jobs.cancel(2);
        c.getSystemService(NotificationManager.class).deleteNotificationChannel("alerts");
    }

    // The link the app was started with, given out once.
    public static String startLink(Activity a) {
        String s = linkOf(a.getIntent());
        if (!s.isEmpty()) a.setIntent(new Intent(a, a.getClass()));
        return s;
    }

    static void linkArrived(Intent i) {
        String s = linkOf(i);
        if (watching && !s.isEmpty()) link(s);      // before that, the app asks for it itself (startLink)
    }

    static void configurationChanged() {
        if (watching) configuration();
    }
}
