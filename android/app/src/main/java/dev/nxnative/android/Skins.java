package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

import java.io.File;
import java.util.HashMap;
import java.util.Map;

import dev.peanuts.touch.SkinZip;

/**
 * The on-screen controller's skins on this device (files/touch-skins, SkinZip): their pictures decoded for ControlsPainter. A picture is checked by its
 * size before it is decoded (at most 4096 x 4096 pixels) and decoded at most about 400 pixels on its longest side; a skin that cannot be read draws as
 * no skin, so a game never stops over one.
 */
final class Skins {
    private Skins() {}

    static final int MAX_SIDE = 4096, DRAW_SIDE = 384;
    private static String cachedKey;
    private static Map<String, Bitmap> cached;

    static File root(Context c) { return new File(c.getFilesDir(), "touch-skins"); }

    /** The pictures of the skin in this folder (a pref's value) by slot, or null for none ("" is the default look) */
    static synchronized Map<String, Bitmap> load(Context c, String folder) {
        if (folder == null || folder.isEmpty()) return null;
        File dir = new File(root(c), folder);
        String key = dir.getPath() + "@" + dir.lastModified();   // a skin installed again under its name is a new folder
        if (key.equals(cachedKey)) return cached;
        Map<String, Bitmap> m = null;
        SkinZip.Skin s = SkinZip.load(root(c), folder);
        if (s == null) android.util.Log.w("nxnative", "on-screen controls: the skin " + folder + " cannot be read: drawn without it");
        else {
            m = new HashMap<>();
            for (Map.Entry<String, String> e : s.images.entrySet()) {
                if (e.getKey().equals(SkinZip.PREVIEW)) continue;
                Bitmap b = decode(new File(dir, e.getValue()), DRAW_SIDE);
                if (b != null) m.put(e.getKey(), b);
            }
            if (m.isEmpty()) m = null;
        }
        cachedKey = key;
        cached = m;
        return m;
    }

    /** A picture's width and height from its header, without decoding it; {0, 0} when it is not one */
    static int[] size(File f) {
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(f.getPath(), o);
        return new int[] {Math.max(0, o.outWidth), Math.max(0, o.outHeight)};
    }

    /** A picture decoded to about side pixels on its longest side at most; null when it is not one, larger than 4096 x 4096, or memory runs short */
    static Bitmap decode(File f, int side) {
        int[] wh = size(f);
        if (wh[0] <= 0 || wh[1] <= 0 || wh[0] > MAX_SIDE || wh[1] > MAX_SIDE) return null;
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inSampleSize = 1;
        while (Math.max(wh[0], wh[1]) / (o.inSampleSize * 2) >= side) o.inSampleSize *= 2;
        try { return BitmapFactory.decodeFile(f.getPath(), o); }
        catch (OutOfMemoryError e) { return null; }
    }

    /** A skin just unpacked (SkinZip.unpack): every picture within 4096 x 4096 and at least one that decodes, else Refused's reason */
    static void check(File dir, SkinZip.Skin s) {
        boolean any = false;
        for (Map.Entry<String, String> e : s.images.entrySet()) {
            int[] wh = size(new File(dir, e.getValue()));
            if (wh[0] > MAX_SIDE || wh[1] > MAX_SIDE)
                throw new IllegalArgumentException(e.getValue() + " is " + wh[0] + " x " + wh[1] + " pixels; a skin's pictures are at most " + MAX_SIDE + " x " + MAX_SIDE + ".");
            if (wh[0] > 0 && !e.getKey().equals(SkinZip.PREVIEW)) any = true;
        }
        if (!any) throw new IllegalArgumentException("None of its pictures can be read.");
    }
}
