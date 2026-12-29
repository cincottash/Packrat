// Scrolling screenshots ("Capture more", Samsung's scroll capture). The phone looks for a view of Android's that scrolls,
// and to it this whole app is one picture. This view is invisible, takes no touch, and is always exactly where the app's
// own list is (src/mobile/ScrollShot.h). Samsung then scrolls that place with touches of its own, which go to the app as a
// finger's do. Android 12 and later ask for the picture piece by piece instead: ScrollPieces.
package org.cincottash.packrat;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.os.Build;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

final class ScrollArea extends View {
    private static int left, top, width, height, whole, at;   // in the window's pixels; no width: nothing scrolls now

    private ScrollArea(Context c) {
        super(c);
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        if (Build.VERSION.SDK_INT >= 31) ScrollPieces.answerFor(this);
    }

    // Called on Qt's thread: where the list is, how long all of it is, and how far it's scrolled.
    static void set(final Activity a, final int x, final int y, final int w, final int h, final int all, final int scrolled) {
        a.runOnUiThread(() -> {
            left = x;
            top = y;
            width = w;
            height = h;
            whole = all;
            at = scrolled;
            place(a);
        });
    }

    // Under Qt's own view: whatever is drawn or touched there never gets as far as this one.
    static void place(Activity a) {
        ViewGroup content = a.findViewById(android.R.id.content);
        if (!(content instanceof FrameLayout) || content.getChildCount() == 0) return;
        View first = content.getChildAt(0);
        ScrollArea v = first instanceof ScrollArea ? (ScrollArea) first : null;
        if (v == null) {
            if (width == 0) return;
            v = new ScrollArea(a);
            content.addView(v, 0, new FrameLayout.LayoutParams(0, 0));
        }
        v.setVisibility(width == 0 ? GONE : VISIBLE);
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) v.getLayoutParams();
        if (p.leftMargin == left && p.topMargin == top && p.width == width && p.height == height) return;
        p.gravity = android.view.Gravity.TOP | android.view.Gravity.LEFT;
        p.leftMargin = left;
        p.topMargin = top;
        p.width = width;
        p.height = height;
        v.setLayoutParams(p);
    }

    // Samsung takes a view for a scrolling one when it has these two of its own.
    @Override public boolean onTouchEvent(MotionEvent e) { return false; }
    @Override protected void onDraw(Canvas c) {}

    @Override public boolean canScrollVertically(int direction) { return direction < 0 ? at > 0 : at + height < whole; }
    @Override protected int computeVerticalScrollRange() { return whole; }
    @Override protected int computeVerticalScrollOffset() { return at; }
    @Override protected int computeVerticalScrollExtent() { return height; }
}
