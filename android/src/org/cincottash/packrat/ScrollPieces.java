// Android's own scrolling screenshot (Android 12 and later): it asks for one piece of the list after the other, and the
// app scrolls there and gives it a picture of it (src/mobile/ScrollShot.h). All of this runs on Android's main thread,
// and nothing here waits for Qt's: the answer comes back later.
package org.cincottash.packrat;

import android.annotation.TargetApi;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.PorterDuff;
import android.graphics.Rect;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.ScrollCaptureCallback;
import android.view.ScrollCaptureSession;
import android.view.Surface;
import android.view.View;

import java.nio.ByteBuffer;
import java.util.function.Consumer;

@TargetApi(31)
final class ScrollPieces implements ScrollCaptureCallback {
    static native void begin();
    static native void piece(int number, int top, int bottom);
    static native void end();

    private static final int LONGEST_MS = 4000;      // no answer from the app after that: there's nothing more

    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Runnable begun;
    private static Consumer<Rect> asked;
    private static Rect wanted;
    private static Surface surface;
    private static int number = 0;

    private final View view;

    private ScrollPieces(View v) { view = v; }

    static void answerFor(View v) {
        v.setScrollCaptureCallback(new ScrollPieces(v));
        v.setScrollCaptureHint(View.SCROLL_CAPTURE_HINT_INCLUDE);
    }

    @Override
    public void onScrollCaptureSearch(CancellationSignal signal, Consumer<Rect> ready) {
        ready.accept(new Rect(0, 0, view.getWidth(), view.getHeight()));
    }

    @Override
    public void onScrollCaptureStart(ScrollCaptureSession session, CancellationSignal signal, Runnable ready) {
        begun = ready;
        begin();
        main.postDelayed(ScrollPieces::hasBegun, LONGEST_MS);
    }

    @Override
    public void onScrollCaptureImageRequest(ScrollCaptureSession session, CancellationSignal signal, Rect area, Consumer<Rect> done) {
        final int mine = ++number;
        asked = done;
        wanted = new Rect(area);
        surface = session.getSurface();
        signal.setOnCancelListener(() -> main.post(() -> answer(mine, null, 0, 0)));
        piece(mine, area.top, area.bottom);
        main.postDelayed(() -> answer(mine, null, 0, 0), LONGEST_MS);
    }

    @Override
    public void onScrollCaptureEnd(Runnable ready) {
        ++number;
        asked = null;
        begun = null;
        end();
        ready.run();
    }

    static void hasBegun() {
        Runnable r = begun;
        begun = null;
        if (r != null) r.run();
    }

    // From Qt's thread: ready for the first piece.
    static void ready() { main.post(ScrollPieces::hasBegun); }

    // From Qt's thread: what there is of the piece, from `top` to `bottom`. The bytes are only good during this call.
    static void give(final int of, ByteBuffer pixels, int width, final int top, final int bottom) {
        Bitmap b = null;
        if (pixels != null && width > 0 && bottom > top) {
            b = Bitmap.createBitmap(width, bottom - top, Bitmap.Config.ARGB_8888);
            b.copyPixelsFromBuffer(pixels);
        }
        final Bitmap picture = b;
        main.post(() -> answer(of, picture, top, bottom));
    }

    private static void answer(int of, Bitmap picture, int top, int bottom) {
        if (of != number || asked == null) return;         // answered already, or no longer wanted
        Consumer<Rect> done = asked;
        asked = null;
        Rect got = new Rect();
        if (picture != null) {
            try {
                Canvas c = surface.lockHardwareCanvas();
                try {
                    c.drawColor(Color.TRANSPARENT, PorterDuff.Mode.CLEAR);
                    c.drawBitmap(picture, 0, 0, null);
                } finally {
                    surface.unlockCanvasAndPost(c);
                }
                got.set(wanted.left, top, wanted.right, bottom);
            } catch (RuntimeException e) {
                Log.w("Packrat", "Scrolling screenshot: " + e);
            }
        }
        done.accept(got);
    }
}
