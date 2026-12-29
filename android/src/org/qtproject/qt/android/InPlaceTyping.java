// Held sideways, Android covers a whole app with its own typing box, unless the app's text view says it doesn't want
// that. Qt's doesn't say so (6.8, 6.10), and in a console one would type blind. This puts a view in its place that does. It is
// in Qt's package because Qt's class is only visible there.
package org.qtproject.qt.android;

import android.content.Context;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import java.lang.reflect.Field;

public final class InPlaceTyping {
    private InPlaceTyping() {}

    private static final class Box extends QtEditText {
        Box(Context context, QtInputConnection.QtInputConnectionListener listener) {
            super(context, listener);
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo out) {
            InputConnection connection = super.onCreateInputConnection(out);
            out.imeOptions |= EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
            return connection;
        }
    }

    // On Android's main thread. Does nothing where it was already done. If a later Qt looks different inside, typing goes
    // on as Qt does it.
    public static void install(View v) {
        if (v instanceof QtWindow) replaceIn((QtWindow) v);
        if (!(v instanceof ViewGroup)) return;
        ViewGroup g = (ViewGroup) v;
        for (int i = 0; i < g.getChildCount(); ++i) install(g.getChildAt(i));
    }

    private static void replaceIn(QtWindow window) {
        try {
            Field text = QtWindow.class.getDeclaredField("m_editText");
            Field listener = QtWindow.class.getDeclaredField("m_inputConnectionListener");
            text.setAccessible(true);
            listener.setAccessible(true);
            QtEditText old = (QtEditText) text.get(window);
            if (old == null || old instanceof Box || old.getParent() != window) return;
            Box box = new Box(window.getContext(), (QtInputConnection.QtInputConnectionListener) listener.get(window));
            box.setImportantForAccessibility(old.getImportantForAccessibility());
            int at = window.indexOfChild(old);
            boolean focused = old.isFocused();
            window.removeView(old);
            window.addView(box, at, old.getLayoutParams());
            text.set(window, box);
            window.updateFocusedEditText();
            if (focused) box.requestFocus();
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w("Packrat", "Typing stays as Qt does it: " + e);
        }
    }
}
