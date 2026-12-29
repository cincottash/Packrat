// Keeps the connection to the server while another app is in front (Settings, Stay Connected in the Background). Without a
// service like this Android cuts an app's connections a few seconds after it leaves the screen. It runs only then: it
// starts when the app is left and ends when it's back, with a notification that says so and has a Disconnect button.
package org.cincottash.packrat;

import android.Manifest;
import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.util.Log;

public class StayConnected extends Service {
    private static final String TAG = "Packrat";
    private static final String CHANNEL = "connected", DISCONNECT = "org.cincottash.packrat.DISCONNECT";
    private static final int NOTE = 1, ASK = 7302;
    private static final long LONGEST_AWAKE = 6 * 60 * 60 * 1000L;

    private static native void ended();            // Disconnect was tapped

    // All of it on Android's main thread.
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static boolean wanted, busy, away;
    private static String title = "", text = "";
    private static int percent = -1;
    private static StayConnected running;
    private PowerManager.WakeLock awake;           // while something is on its way, with the screen off

    // What the app is doing now (from C++). on: there is a connection to keep.
    public static void set(Context c, boolean on, String newTitle, String newText, int newPercent, boolean isBusy) {
        final Context app = c.getApplicationContext();
        main.post(() -> {
            wanted = on;
            title = newTitle;
            text = newText;
            percent = newPercent;
            busy = isBusy;
            if (running == null) {
                if (away) start(app);
            } else if (!wanted) {
                running.end();
            } else {
                running.show();
            }
        });
    }

    static void left(Context c) {
        away = true;
        start(c.getApplicationContext());
    }

    static void back() {
        away = false;
        if (running != null) running.end();
    }

    private static void start(Context app) {
        if (!wanted || running != null) return;
        try {
            app.startForegroundService(new Intent(app, StayConnected.class));
        } catch (RuntimeException e) {
            // Android allows it only within seconds after the app was on the screen.
            Log.w(TAG, "Not staying connected: " + e);
        }
    }

    public static boolean mayNotify(Context c) {
        NotificationManager m = c.getSystemService(NotificationManager.class);
        return m != null && m.areNotificationsEnabled();
    }

    // Android's own question; or, where that was refused before, its page of this app's notifications.
    public static void askToNotify(final Activity a, final boolean page) {
        a.runOnUiThread(() -> {
            if (Build.VERSION.SDK_INT >= 33 && !page) {
                if (a.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
                    a.requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, ASK);
                return;
            }
            try {
                a.startActivity(new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, a.getPackageName()));
            } catch (RuntimeException e) {
                Log.w(TAG, "The notification settings: " + e);
            }
        });
    }

    @Override
    public void onCreate() {
        super.onCreate();
        NotificationChannel c = new NotificationChannel(CHANNEL, "Staying Connected", NotificationManager.IMPORTANCE_LOW);
        c.setDescription("While the app stays connected to your server in the background");
        c.setShowBadge(false);
        getSystemService(NotificationManager.class).createNotificationChannel(c);
        awake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Packrat:transfer");
        awake.setReferenceCounted(false);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        // First of all: a service that was started this way has to show itself, whatever comes then.
        try {
            if (Build.VERSION.SDK_INT >= 29) startForeground(NOTE, note(), ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            else startForeground(NOTE, note());
        } catch (RuntimeException e) {
            Log.w(TAG, "Not staying connected: " + e);
            stopSelf();
            return START_NOT_STICKY;
        }
        running = this;
        if (intent != null && DISCONNECT.equals(intent.getAction())) {
            wanted = false;
            ended();
        }
        if (!wanted || !away) end();
        else show();
        return START_NOT_STICKY;                   // without the app's own process there's nothing to keep
    }

    private void show() {
        if (busy) awake.acquire(LONGEST_AWAKE);
        else if (awake.isHeld()) awake.release();
        getSystemService(NotificationManager.class).notify(NOTE, note());
    }

    private void end() {
        running = null;
        if (awake.isHeld()) awake.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    private Notification note() {
        Intent open = getPackageManager().getLaunchIntentForPackage(getPackageName());
        PendingIntent toApp = open == null ? null : PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent off = PendingIntent.getService(this, 1, new Intent(this, StayConnected.class).setAction(DISCONNECT),
                                                     PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Notification.Builder b = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.icon_monochrome).setContentTitle(title).setContentText(text)
            .setContentIntent(toApp).setOngoing(true).setOnlyAlertOnce(true).setShowWhen(false)
            .setCategory(Notification.CATEGORY_SERVICE).setVisibility(Notification.VISIBILITY_PRIVATE)
            .addAction(new Notification.Action.Builder(Icon.createWithResource(this, R.drawable.icon_monochrome), "Disconnect", off).build());
        if (percent >= 0) b.setProgress(100, percent, false);
        if (Build.VERSION.SDK_INT >= 31) b.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        return b.build();
    }

    @Override
    public void onDestroy() {
        if (running == this) running = null;
        if (awake != null && awake.isHeld()) awake.release();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
