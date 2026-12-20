package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageDecoder;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/**
 * The picture under the layout editor without a game (TouchEditor) and the On-screen controller page's preview, where the game's picture goes: the last frame
 * of a game, kept when the game pauses (GameCapture.keepFrame), or a picture of the player's own; touch_controls pref "backdrop": "game" (the default), "own"
 * or "none". A game's page shows that game's frame, the page for all games the newest one. Files in files/touch-frames: "<title ID>.jpg" and "own.jpg", each at
 * most MAX_SIDE on its longest side, written to a .tmp first and renamed, so a half-written file is never read.
 */
final class EditorBackdrop {
    private EditorBackdrop() {}

    static final String PREF = "backdrop", GAME = "game", OWN = "own", NONE = "none";
    static final String[] MODES = {GAME, OWN, NONE};
    static final String[] NAMES = {"The last game played", "A picture of your own", "None"};
    static final int MAX_SIDE = 1280;

    static File dir(Context c) { return new File(c.getFilesDir(), "touch-frames"); }

    /** A title ID as a file name: 16 hex digits, nothing else (the name comes from the game's start) */
    static boolean titleId(String id) { return id != null && id.matches("[0-9A-Fa-f]{16}"); }

    static String mode(Context c) {
        String m = Prefs.open(c, "touch_controls").getString(PREF, GAME);
        for (String k : MODES) if (k.equals(m)) return k;
        return GAME;
    }

    /** The picture for titleId's page (null: the page for all games), decoded; null for none */
    static Bitmap load(Context c, String titleId) {
        String m = mode(c);
        File f = null;
        if (OWN.equals(m)) f = new File(dir(c), "own.jpg");
        else if (GAME.equals(m)) {
            if (titleId(titleId)) f = new File(dir(c), titleId.toUpperCase(java.util.Locale.ROOT) + ".jpg");
            if (f == null || !f.isFile()) f = newest(c);   // a game never played yet, or all games: the newest frame
        }
        return f != null && f.isFile() ? BitmapFactory.decodeFile(f.getPath()) : null;
    }

    /** The newest game's frame, or null */
    private static File newest(Context c) {
        File[] fs = dir(c).listFiles((d, n) -> n.matches("[0-9A-F]{16}\\.jpg"));
        File best = null;
        if (fs != null) for (File f : fs) if (best == null || f.lastModified() > best.lastModified()) best = f;
        return best;
    }

    /** A game's last frame (already at most MAX_SIDE), as its JPEG; off the main thread */
    static void keep(Context c, String titleId, Bitmap bmp) {
        if (!titleId(titleId)) return;
        write(new File(dir(c), titleId.toUpperCase(java.util.Locale.ROOT) + ".jpg"), bmp);
    }

    /** A picture of the player's own from the picker, decoded at most MAX_SIDE and kept as own.jpg; false when it is not a picture that decodes. Off the main
     *  thread */
    static boolean own(Context c, Uri uri) {
        Bitmap b;
        try {
            b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(c.getContentResolver(), uri), (d, info, src) -> {
                int w = info.getSize().getWidth(), h = info.getSize().getHeight(), m = Math.max(w, h);
                if (m > MAX_SIDE) d.setTargetSize(Math.max(1, w * MAX_SIDE / m), Math.max(1, h * MAX_SIDE / m));   // never the whole picture in memory at full size
                d.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            });
        } catch (IOException | RuntimeException e) {
            return false;
        }
        boolean ok = write(new File(dir(c), "own.jpg"), b);
        b.recycle();
        return ok;
    }

    /** A picture from a .pnc (Pnc.BACKDROP), decoded at most MAX_SIDE and kept as own.jpg; false when it does not decode. Off the main thread */
    static boolean own(Context c, byte[] bytes) {
        Bitmap b;
        try {
            b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(java.nio.ByteBuffer.wrap(bytes)), (d, info, src) -> {
                int w = info.getSize().getWidth(), h = info.getSize().getHeight(), m = Math.max(w, h);
                if (m > MAX_SIDE) d.setTargetSize(Math.max(1, w * MAX_SIDE / m), Math.max(1, h * MAX_SIDE / m));
                d.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            });
        } catch (IOException | RuntimeException e) {
            return false;
        }
        boolean ok = write(new File(dir(c), "own.jpg"), b);
        b.recycle();
        return ok;
    }

    private static boolean write(File to, Bitmap bmp) {
        File d = to.getParentFile(), tmp = new File(d, to.getName() + ".tmp");
        if (d == null || !d.isDirectory() && !d.mkdirs()) return false;
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            if (!bmp.compress(Bitmap.CompressFormat.JPEG, 82, out)) throw new IOException("not written");
        } catch (IOException e) {
            if (!tmp.delete()) tmp.deleteOnExit();   // our own half-written .tmp
            return false;
        }
        return tmp.renameTo(to);
    }
}
