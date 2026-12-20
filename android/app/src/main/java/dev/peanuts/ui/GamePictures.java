package dev.peanuts.ui;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.net.Uri;
import android.util.Log;
import android.widget.LinearLayout;
import android.widget.Toast;

import dev.peanuts.PeanutsPrefs;
import dev.peanuts.folders.FrontendMedia;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * Game options › Pictures: a game's cover and its banner, chosen from the device. The game itself only brings a square cover (control data, one per
 * language; Peanuts keeps the English one as files/icons/&lt;title ID&gt;.png). A cover the player chooses takes that file's place, so Home, the game page,
 * the bottom screen's card, the start ring, the in-game menu and the home-screen shortcut all show it with no change of their own; the game's cover is
 * kept beside it and comes back with "From the game". A banner is a wide picture Game art shows behind both screens instead of the blurred cover.
 * Everything stays in the app's storage, per game (files/peanuts-pictures/&lt;title ID&gt;/).
 * <p>
 * With a Frontend pictures folder (Settings › Library, FolderKinds.MEDIA) the pictures a frontend such as ES-DE or Cocoon scraped come first: each scan
 * ({@link #sync}) copies a game's cover and banner from there, and again when the frontend's file changes. A picture the player chose, or "From the game"
 * and "Remove", stays until "Fetch from the frontend again". Where each picture came from is a small file beside it (cover.from, banner.from): no file is
 * the player's own picture, or the game's when there is none.
 */
public final class GamePictures {
    private GamePictures() {}

    /** MainActivity's pickers (LibrarySettings.result) */
    static final int REQ_COVER = 88, REQ_BANNER = 89;
    private static final int COVER_PX = 512, BANNER_PX = 1920, MAX_BYTES = 40 << 20;
    private static final String TAG = "PeanutsPictures";

    private static File dir(Context c, String id) { return new File(new File(c.getFilesDir(), "peanuts-pictures"), id.toUpperCase(Locale.ROOT)); }

    static File banner(Context c, String id) { return new File(dir(c, id), "banner.jpg"); }

    /** The game's own cover while one of the player's stands in for it */
    private static File gameCover(Context c, String id) { return new File(dir(c, id), "game-cover.png"); }

    /** The game's own cover wherever it is now: kept aside while a picture stands in, else in its place (LibraryScanner.keep puts it beside a .nup) */
    static File gameIcon(Context c, String id) { return ownCover(c, id) ? gameCover(c, id) : shown(c, id); }

    private static File shown(Context c, String id) { return new File(PeanutsPrefs.iconsDir(c), id.toUpperCase(Locale.ROOT) + ".png"); }

    /** Whether a picture stands in for the game's cover (the player's or the frontend's) */
    public static boolean ownCover(Context c, String id) { return gameCover(c, id).isFile(); }

    /** Where a picture came from: "frontend\t&lt;ES-DE|Cocoon&gt;\t&lt;FrontendMedia.signature&gt;", "game" (the cover: the player chose the game's), "none" (the
     *  banner: the player removed it); no file: the player's picture, or none yet */
    private static File from(Context c, String id, String what) { return new File(dir(c, id), what + ".from"); }
    private static final String FRONTEND = "frontend\t";

    private static String mark(File f) {
        try { return f.isFile() ? new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : null; } catch (IOException e) { return null; }
    }

    private static void mark(File f, String v) throws IOException {
        if (v == null) { Files.deleteIfExists(f.toPath()); return; }
        f.getParentFile().mkdirs();
        Files.write(f.toPath(), v.getBytes(StandardCharsets.UTF_8));
    }

    /** "ES-DE" or "Cocoon" when the frontend's picture is the one shown, else null */
    private static String frontendOf(String m) { return m != null && m.startsWith(FRONTEND) ? m.split("\t", 3)[1] : null; }

    /** The group at the top of Game options (GamePage): Cover and Banner, each opening its choice */
    static void rows(Activity a, LinearLayout body, String id, Runnable again) {
        PUi.add(body, PUi.section(a, "Pictures"), body.getChildCount() == 0 ? 6 : 18);
        LinearLayout card = PUi.add(body, PUi.listCard(a), 6);
        String cf = frontendOf(mark(from(a, id, "cover"))), bf = frontendOf(mark(from(a, id, "banner")));
        PUi.Setting cover = new PUi.Setting(a, "", "Cover", Haptics.on(Haptics.Word.TICK, v -> coverChoice(a, id, again)))
                .value(cf != null ? "From " + cf : ownCover(a, id) ? "Your picture" : "From the game").chevron(a);
        look(cover.view, "picture");
        card.addView(cover.view);
        String where = ", behind both screens in Game art";
        PUi.Setting banner = new PUi.Setting(a, "", "Banner", Haptics.on(Haptics.Word.TICK, v -> bannerChoice(a, id, again)))
                .value(!banner(a, id).isFile() ? "None" : (bf != null ? "From " + bf : "Your picture") + where).chevron(a);
        look(banner.view, "screen_landscape");
        card.addView(banner.view);
        PUi.add(body, PUi.small(a, PeanutsPrefs.mediaDirs(a).isEmpty()
                ? "Pictures from this device. They stay in the app and only change how the game is shown. Settings › Library › Add folder › Frontend pictures takes them from ES-DE or Cocoon."
                : "Your frontend's pictures come first. A picture you choose here stays until you fetch from the frontend again."), 6);
    }

    /** A row in the game page's measures, with one of the app's icons (as CheatsPage's rows) */
    private static void look(LinearLayout r, String icon) {
        Context c = r.getContext();
        android.view.View tile = r.getChildAt(0);
        android.view.ViewGroup.LayoutParams lp = tile.getLayoutParams();
        lp.width = lp.height = PUi.dp(c, 36);
        tile.setLayoutParams(lp);
        tile.setBackground(PUi.round(PUi.col(c, dev.nxnative.android.R.color.bn_tint), PUi.dp(c, 11), 0, 0));
        r.setPadding(PUi.dp(c, 10), PUi.dp(c, 7), PUi.dp(c, 10), PUi.dp(c, 7));
        r.setMinimumHeight(PUi.dp(c, 52));
        r.setFocusable(true);
        LinearLayout col = (LinearLayout) r.getChildAt(1);
        col.setPadding(PUi.dp(c, 12), 0, PUi.dp(c, 8), 0);
        ((android.widget.TextView) col.getChildAt(0)).setTextSize(15);
        Icons.tile((android.widget.TextView) tile, icon);
    }

    private static final String FETCH = "Fetch from the frontend again";

    private static void coverChoice(Activity a, String id, Runnable again) {
        List<String> items = new ArrayList<>(Collections.singletonList("Choose a picture…"));
        if (!PeanutsPrefs.mediaDirs(a).isEmpty()) items.add(FETCH);
        if (ownCover(a, id)) items.add("From the game");
        new Sheet(a).setTitle("Cover").setItems(items.toArray(new String[0]), (d, which) -> {
            String w = items.get(which);
            if (which == 0) pick(a, id, REQ_COVER);
            else if (w.equals(FETCH)) fetch(a, id, true, again);
            else work(a, again, () -> fromGame(a, id), null);
        }).show();
    }

    private static void bannerChoice(Activity a, String id, Runnable again) {
        List<String> items = new ArrayList<>(Collections.singletonList("Choose a picture…"));
        if (!PeanutsPrefs.mediaDirs(a).isEmpty()) items.add(FETCH);
        if (banner(a, id).isFile()) items.add("Remove");
        new Sheet(a).setTitle("Banner").setItems(items.toArray(new String[0]), (d, which) -> {
            String w = items.get(which);
            if (which == 0) pick(a, id, REQ_BANNER);
            else if (w.equals(FETCH)) fetch(a, id, false, again);
            else work(a, again, () -> { Files.deleteIfExists(banner(a, id).toPath()); mark(from(a, id, "banner"), "none"); GameArt.pictureChanged(id); }, null);
        }).show();
    }

    /** "Fetch from the frontend again": the frontend's picture now, whatever was chosen before; when it has none yet, a note and nothing changes */
    private static void fetch(Activity a, String id, boolean cover, Runnable again) {
        boolean[] found = {false};
        work(a, () -> {
            if (!found[0]) Toasts.makeText(a, "No " + (cover ? "cover" : "banner") + " for this game in your frontend yet.", Toast.LENGTH_LONG).show();
            if (again != null) again.run();
        }, () -> {
            LibraryScanner.Title game = null;
            for (LibraryScanner.Title x : games(Library.titlesNow(), Upstream.games(a))) if (x.titleId.equalsIgnoreCase(id)) game = x;
            found[0] = frontend(a, id, game == null ? "" : game.name, names(game), cover, null, roots(a, cover ? FrontendMedia.COVER : FrontendMedia.BANNER));
        }, null);
    }

    /** Every game the library knows: the scan's, then the ones in upstream's game list it did not see (a game added there whose files are elsewhere) */
    static List<LibraryScanner.Title> games(List<LibraryScanner.Title> titles, List<Upstream.Entry> list) {
        List<LibraryScanner.Title> out = new ArrayList<>(titles);
        for (Upstream.Entry e : list) {
            boolean seen = e.titleId == null || e.titleId.isEmpty() || e.gameDir == null;
            for (LibraryScanner.Title t : out) seen |= t.titleId.equalsIgnoreCase(e.titleId);
            if (seen) continue;
            LibraryScanner.Title t = new LibraryScanner.Title(e.titleId);
            t.name = e.name;
            t.home = new File(e.gameDir);
            out.add(t);
        }
        return out;
    }

    /** The game's file and folder names without their extensions: how frontends name its pictures */
    private static List<String> names(LibraryScanner.Title t) {
        List<String> out = new ArrayList<>();
        if (t == null) return out;
        List<LibraryScanner.Source> all = new ArrayList<>(t.originals);
        if (t.base != null) all.add(t.base);
        all.addAll(t.updates);
        for (LibraryScanner.Source s : all) out.add(FrontendMedia.stem(s.file.getName()));
        if (t.home != null) { out.add(t.home.getName()); out.add(FrontendMedia.stem(t.home.getName())); }
        return out;
    }

    /** Each Frontend pictures folder's index of these types, the first folder first (folders without ES-DE's or Cocoon's layout left out) */
    private static List<FrontendMedia.Index> roots(Context c, List<String> types) {
        List<FrontendMedia.Index> out = new ArrayList<>();
        for (String p : PeanutsPrefs.mediaDirs(c)) {
            File sys = FrontendMedia.systemDir(new File(p));
            if (sys != null) out.add(new FrontendMedia.Index(sys, types));
        }
        return out;
    }

    /**
     * The frontend's cover or banner of a game in its place, marked as the frontend's; true when the frontend has one. last: what the mark says now, and
     * the same file again is not read twice (sync); null reads it whatever (Fetch)
     */
    private static boolean frontend(Context c, String id, String title, List<String> names, boolean cover, String last, List<FrontendMedia.Index> roots) throws IOException {
        for (FrontendMedia.Index ix : roots) {
            File f = FrontendMedia.find(ix, id, title, names);
            if (f == null) continue;
            String m = FRONTEND + ix.layout + "\t" + FrontendMedia.signature(f);
            if (m.equals(last)) return true;
            try (InputStream in = new FileInputStream(f)) { if (cover) setCover(c, id, in); else setBanner(c, id, in); }
            mark(from(c, id, cover ? "cover" : "banner"), m);
            return true;
        }
        return false;
    }

    /**
     * After each scan (Library.scan, its own thread): every game whose cover or banner follows the frontend (no picture of the player's, no "From the
     * game" or "Remove") takes the frontend's, read again only when that file changed. A picture that fails to read is left out, the others go on
     */
    static void sync(Context c, List<LibraryScanner.Title> titles, List<Upstream.Entry> list) {
        if (PeanutsPrefs.mediaDirs(c).isEmpty()) return;
        List<FrontendMedia.Index> covers = roots(c, FrontendMedia.COVER), banners = roots(c, FrontendMedia.BANNER);
        if (covers.isEmpty()) return;
        for (LibraryScanner.Title t : games(titles, list)) {
            String id = t.titleId.toUpperCase(Locale.ROOT);
            List<String> names = names(t);
            try {
                String m = mark(from(c, id, "cover"));
                if (m == null ? !gameCover(c, id).isFile() : m.startsWith(FRONTEND)) frontend(c, id, t.name, names, true, m, covers);
                m = mark(from(c, id, "banner"));
                if (m == null ? !banner(c, id).isFile() : m.startsWith(FRONTEND)) frontend(c, id, t.name, names, false, m, banners);
            } catch (IOException | RuntimeException e) { Log.w(TAG, "frontend pictures of " + id + ": " + e); }
        }
    }

    private static String pending;
    private static Runnable pendingAgain;

    private static void pick(Activity a, String id, int request) {
        pending = id;
        pendingAgain = GamePage.again();
        PeanutsPrefs.pictureFor(a, id);   // Android may make the app anew while the picker shows
        try { a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("image/*"), request); }
        catch (android.content.ActivityNotFoundException e) { Toasts.makeText(a, "No app on this device can pick a picture.", Toast.LENGTH_LONG).show(); }
    }

    /** MainActivity.onActivityResult through LibrarySettings.result: the picked picture becomes the game's cover or banner */
    static boolean result(Activity a, int request, int result, Intent data) {
        if (request != REQ_COVER && request != REQ_BANNER) return false;
        Uri uri = result == Activity.RESULT_OK && data != null ? data.getData() : null;
        String id = pending != null ? pending : PeanutsPrefs.pictureFor(a);
        Runnable again = pendingAgain;
        pending = null;
        pendingAgain = null;
        if (uri == null || id == null || id.isEmpty()) return true;
        work(a, again, () -> {
            try (InputStream in = a.getContentResolver().openInputStream(uri)) {
                if (in == null) throw new IOException("no stream");
                if (request == REQ_COVER) setCover(a, id, in); else setBanner(a, id, in);
                mark(from(a, id, request == REQ_COVER ? "cover" : "banner"), "own");   // the player's own: the frontend's no longer replaces it
            }
        }, "That file is not a picture this phone can read.");
        return true;
    }

    private interface Job { void run() throws IOException; }

    /** Off the main thread; then the game page again (it reads the pictures anew), or a short note when the file could not be read */
    private static void work(Activity a, Runnable again, Job job, String failed) {
        new Thread(() -> {
            boolean ok = true;
            try { job.run(); } catch (IOException | RuntimeException e) { Log.w(TAG, "pictures: " + e); ok = false; }   // a SecurityException too: a picker grant gone
            boolean done = ok;
            a.runOnUiThread(() -> {
                if (!done && failed != null) Toasts.makeText(a, failed, Toast.LENGTH_LONG).show();
                if (again != null && !a.isFinishing()) again.run();
            });
        }, "peanuts-pictures").start();
    }

    /** A picture as the cover: cut square from its middle, COVER_PX wide, in the place the app reads covers from (the game's own kept first) */
    static void setCover(Context c, String id, InputStream in) throws IOException {
        Bitmap b = decode(in, COVER_PX, false);
        int s = Math.min(b.getWidth(), b.getHeight());
        Bitmap sq = Bitmap.createBitmap(COVER_PX, COVER_PX, Bitmap.Config.ARGB_8888);
        new Canvas(sq).drawBitmap(b, new android.graphics.Rect((b.getWidth() - s) / 2, (b.getHeight() - s) / 2, (b.getWidth() + s) / 2, (b.getHeight() + s) / 2),
                new RectF(0, 0, COVER_PX, COVER_PX), new Paint(Paint.FILTER_BITMAP_FLAG));
        File shown = shown(c, id), kept = gameCover(c, id);
        kept.getParentFile().mkdirs();
        if (!kept.isFile() && shown.isFile()) Files.copy(shown.toPath(), kept.toPath());   // the game's cover, once: "From the game" brings it back
        write(sq, Bitmap.CompressFormat.PNG, shown);
        changed(c, id, sq);
    }

    /** The game's own cover back in its place */
    static void fromGame(Context c, String id) throws IOException {
        File kept = gameCover(c, id), shown = shown(c, id);
        mark(from(c, id, "cover"), "game");   // and it stays: the frontend's no longer replaces it
        if (!kept.isFile()) return;
        Files.move(kept.toPath(), shown.toPath(), StandardCopyOption.REPLACE_EXISTING);
        changed(c, id, BitmapFactory.decodeFile(shown.getPath()));
    }

    static void setBanner(Context c, String id, InputStream in) throws IOException {
        Bitmap b = Shade.fit(decode(in, BANNER_PX, true), BANNER_PX);
        File f = banner(c, id);
        f.getParentFile().mkdirs();
        write(b, Bitmap.CompressFormat.JPEG, f);
        GameArt.pictureChanged(id);
    }

    private static void changed(Context c, String id, Bitmap b) {
        Library.coverChanged(id.toUpperCase(Locale.ROOT), b);
        GameArt.pictureChanged(id);
    }

    /** A picture read whole (at most MAX_BYTES), decoded at no less than max px on its short side (a cover's square cut), or on its long side (longSide:
     *  a banner, fitted by its long side; a panorama decoded by its short side would be far larger than the banner needs); never null */
    private static Bitmap decode(InputStream in, int max, boolean longSide) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[65536];
        int n;
        while ((n = in.read(buf)) > 0) {
            out.write(buf, 0, n);
            if (out.size() > MAX_BYTES) throw new IOException("larger than " + (MAX_BYTES >> 20) + " MB");
        }
        byte[] data = out.toByteArray();
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(data, 0, data.length, o);
        if (o.outWidth <= 0 || o.outHeight <= 0) throw new IOException("not a picture");
        o.inJustDecodeBounds = false;
        o.inSampleSize = 1;
        int side = longSide ? Math.max(o.outWidth, o.outHeight) : Math.min(o.outWidth, o.outHeight);
        while (side / (o.inSampleSize * 2) >= max) o.inSampleSize *= 2;
        Bitmap b = BitmapFactory.decodeByteArray(data, 0, data.length, o);
        if (b == null) throw new IOException("not a picture");
        return b;
    }

    /** A whole file or none: written beside, then moved over */
    private static void write(Bitmap b, Bitmap.CompressFormat f, File to) throws IOException {
        File tmp = new File(to.getPath() + ".new");
        to.getParentFile().mkdirs();
        try (OutputStream out = new FileOutputStream(tmp)) { if (!b.compress(f, 90, out)) throw new IOException("compress"); }
        Files.move(tmp.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
    }
}
