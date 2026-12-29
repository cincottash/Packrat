// New files in the phone's Download folder, under "Packrat" (called from src/mobile/SavedFiles.cpp, on the transfer's
// thread). From Android 10 on Android's own list of files makes them: no permission is needed for an app's own files, and
// a name that's taken gets a number.
package org.cincottash.packrat;

import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.util.Log;
import android.webkit.MimeTypeMap;

import java.io.File;
import java.util.Locale;

public class SavedFiles {
    private static final String TAG = "Packrat";

    // Before Android 10: the app's own folder on the shared storage.
    public static String folder(Context c) {
        File f = c.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
        return (f != null ? f : c.getFilesDir()).getPath();
    }

    // The new file's address, or "!" and why it couldn't be made. Other apps don't see it before finish().
    public static String create(Context c, String folder, String name) {
        try {
            int dot = name.lastIndexOf('.');
            String type = dot < 0 ? null : MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT));
            ContentValues v = new ContentValues();
            v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
            v.put(MediaStore.MediaColumns.MIME_TYPE, type != null ? type : "application/octet-stream");
            v.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/Packrat" + (folder.isEmpty() ? "" : "/" + folder));
            v.put(MediaStore.MediaColumns.IS_PENDING, 1);
            Uri u = c.getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
            return u != null ? u.toString() : "!";
        } catch (Exception e) {
            Log.w(TAG, "A file in Download", e);
            return "!" + e.getMessage();
        }
    }

    // A descriptor to write to, for the caller to close; below 0: it couldn't be opened.
    public static int open(Context c, String made) {
        try (ParcelFileDescriptor p = c.getContentResolver().openFileDescriptor(Uri.parse(made), "w")) {
            return p != null ? p.detachFd() : -1;
        } catch (Exception e) {
            Log.w(TAG, "A file in Download", e);
            return -1;
        }
    }

    public static void finish(Context c, String made) {
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.IS_PENDING, 0);
        c.getContentResolver().update(Uri.parse(made), v, null, null);
    }

    public static void remove(Context c, String made) {
        c.getContentResolver().delete(Uri.parse(made), null, null);
    }
}
