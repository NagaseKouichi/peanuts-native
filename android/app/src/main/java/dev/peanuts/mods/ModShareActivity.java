package dev.peanuts.mods;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Collection;
import java.util.List;

import dev.peanuts.ui.PUi;

/**
 * Add mod: a mod's zip another app hands over, by "Open with" (VIEW) or Share (SEND), as the alias "Add mod" in the manifest. It finds the game the mod
 * is for (ModShare.games: a mod the mod kit list knows by its files, else a game's title ID folder in the zip), else asks which of the built games, then installs
 * it as Install mod… does (ModsSection.installShared: the same import, kit question, build with mods and end). A RAR or a 7z, or a file that is not a zip, is
 * refused with what to do; nothing is added then. The file is read where it lies; one only another app can read is copied into the cache first
 * (mod_share_*.zip, which ModImportUi.sweepStaging takes away a day later when the app stopped in the middle), and that copy goes when the install ends or is cancelled.
 */
public final class ModShareActivity extends Activity {
    private static final Handler UI = new Handler(Looper.getMainLooper());

    private volatile boolean stop;      // Cancel while the zip is copied
    private boolean moving;             // a dialog closes because the next step's shows: the page stays
    private volatile File held;         // this page's own copy while it asks about it: goes with the page
    private boolean installing;         // the copy is the install's now

    // Android relaunches the page on changes it cannot opt out of (an app's assets changing while memory is short): the old page stops its copy and drops it,
    // the new one starts over. An install already running goes on in the app, and its end shows as a toast.

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (b != null && b.getBoolean("installing")) {
            dev.peanuts.ui.Toasts.makeText(getApplicationContext(), "The mod is still being added. It shows in the game's Mods & Cheats when it is done.", Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        Intent i = getIntent();
        Uri u = Intent.ACTION_SEND.equals(i.getAction()) ? i.getParcelableExtra(Intent.EXTRA_STREAM) : i.getData();
        if (u == null) { end("Nothing added", "This share holds no file. Share a mod's zip with Peanuts Native."); return; }
        String[] meta = meta(u);
        new Thread(() -> take(u, meta[0], i.getType() != null ? i.getType() : getContentResolver().getType(u), meta[1] == null ? -1 : Long.parseLong(meta[1])), "peanuts-mod-share").start();
    }

    /** Off the main thread: what the file is, the file to read, the game */
    private void take(Uri u, String name, String mime, long size) {
        byte[] head = head(u);
        ModShare.Kind kind = ModShare.kind(name, mime, head);
        if (kind == ModShare.Kind.RAR || kind == ModShare.Kind.SEVEN_ZIP) {
            end("Not added", "Peanuts Native adds zip files. Extract this " + (kind == ModShare.Kind.RAR ? "RAR" : "7z") + " file with a file manager, then share a zip with "
                    + "Peanuts Native, or add the folder in the game's Mods & Cheats.");
            return;
        }
        if (kind != ModShare.Kind.ZIP) { end("Not added", "This file is not a zip, so nothing was added. Share a mod's zip with Peanuts Native."); return; }
        String local = ModImportUi.localPath(this, u);
        File zip = local != null && new File(local).canRead() ? new File(local) : null;
        boolean own = zip == null;
        if (own) {
            zip = copy(u, size);
            if (zip == null) return;   // said why, or cancelled
            held = zip;
            if (stop) { zip.delete(); return; }   // the page went while the copy ended
        }
        Collection<String> names = names(zip);
        if (names == null) {
            if (own) zip.delete();
            end("Not added", "This zip cannot be read. It may be damaged or still downloading. Nothing was added.");
            return;
        }
        List<String[]> games = dev.nxnative.android.GamePagePort.games(this), built = new ArrayList<>();
        List<String> ids = new ArrayList<>();
        for (String[] g : games) {
            if (!ids.contains(g[0])) ids.add(g[0]);
            if (g[3] != null && !g[3].isEmpty() && new File(g[3], "pack.tsv").isFile()) built.add(g);
        }
        List<String> found = ModShare.games(names, ids, id -> dev.peanuts.build.ModKits.of(this, id, names) != null);
        File f = zip;
        UI.post(() -> ask(f, own, name, found, built));
    }

    /** Which game: the one found, asked once; several found or none, a list of the built games */
    private void ask(File zip, boolean own, String name, List<String> found, List<String[]> built) {
        if (gone()) { if (own) zip.delete(); return; }
        if (built.isEmpty()) { if (own) zip.delete(); end("Not added", "No game is built yet. A mod goes into a game's build: build the game once, then add the mod again."); return; }
        String[] one = found.size() == 1 ? of(built, found.get(0)) : null;   // a game found but not built: the list, since Add could not go on
        if (one != null) {
            dev.peanuts.ui.Sheet.Body box = column();
            box.text((name == null ? "This zip" : name) + " is a mod for " + one[1] + ".");
            box.note("It is added to the game's Mods & Cheats and is on from the game's next start.");
            AlertDialog.Builder d = PUi.sheet(this, "Add mod", box).setPositiveButton("Add", (x, w) -> { moving = true; install(zip, own, name, one); })
                    .setNegativeButton("Cancel", null);
            if (built.size() > 1) d.setNeutralButton("Another game", (x, w) -> { moving = true; list(zip, own, name, built); });
            show(d, zip, own);
            return;
        }
        list(zip, own, name, built);
    }

    private void list(File zip, boolean own, String name, List<String[]> built) {
        String[] labels = new String[built.size()];
        for (int k = 0; k < labels.length; k++) labels[k] = built.get(k)[1];
        show(new dev.peanuts.ui.Sheet(this).setTitle("Which game is " + (name == null ? "this mod" : name) + " for?")
                .setItems(labels, (x, w) -> { moving = true; install(zip, own, name, built.get(w)); }).setNegativeButton("Cancel", null), zip, own);
    }

    /** The install, as Install mod… does it, with how far it is */
    private void install(File zip, boolean own, String name, String[] g) {
        held = null;
        installing = true;
        dev.peanuts.ui.Sheet.Body box = column();
        TextView text = box.text("Starting…");
        ProgressBar bar = box.group(PUi.progress(this));
        bar.setIndeterminate(true);
        bar.setMax(1000);
        AlertDialog wait = PUi.sheet(this, "Adding to " + g[1], box).setCancelable(false).create();
        wait.show();   // before the install, which can end before it returns (a zip too large for the free space)
        String problem = dev.peanuts.settings.ModsSection.installShared(this, g[0], g[1], g[2], g[3], zip, own, name, (done, total, file) -> {
            text.setText(total > 0 ? PUi.joined((done * 100 / total) + " %", file) : file);
            bar.setIndeterminate(total <= 0);
            if (total > 0) bar.setProgress((int) (done * 1000 / total));
        }, (ok, message) -> {
            if (!gone()) wait.dismiss();
            if (gone()) { dev.peanuts.ui.Toasts.makeText(getApplicationContext(), message, Toast.LENGTH_LONG).show(); return; }
            if (ok) dev.peanuts.ui.Feel.accepted(this); else dev.peanuts.ui.Feel.refused(this);
            AlertDialog r = new dev.peanuts.ui.Sheet(this).setTitle(ok ? "Mod added" : "Not added").setMessage(message)
                    .setPositiveButton("OK", null).create();
            r.setOnDismissListener(x -> { if (ok) dev.peanuts.settings.ModsSection.sharedShaders(this, g[0], g[1], g[2], g[3], this::finish); else finish(); });
            r.show();
        }, dir -> dev.peanuts.ui.ModCatalogUi.recordShared(this, g[0], dir));
        if (problem != null) { wait.dismiss(); if (own) zip.delete(); end("Not added", problem); }
    }

    /** A copy into the cache of a file only another app can read, with Cancel; null when it was not made (said why, or cancelled; its part is gone) */
    private File copy(Uri u, long size) {
        File cache = getCacheDir(), out = new File(cache, "mod_share_" + System.nanoTime() + ".zip");
        if (size > 0 && cache.getUsableSpace() < size + (256L << 20)) { end("Not added", "There is not enough free space to read this zip. Free up space, then share it again."); return null; }
        TextView[] text = new TextView[1];
        ProgressBar[] bar = new ProgressBar[1];
        AlertDialog[] d = new AlertDialog[1];
        UI.post(() -> {
            if (gone()) { stop = true; return; }
            dev.peanuts.ui.Sheet.Body box = column();
            text[0] = box.text("Reading the zip…");
            bar[0] = box.group(PUi.progress(this));
            bar[0].setIndeterminate(size <= 0);
            bar[0].setMax(1000);
            d[0] = PUi.sheet(this, "Add mod", box).setCancelable(false).setNegativeButton("Cancel", (x, w) -> stop = true).create();
            d[0].show();
        });
        try (InputStream in = getContentResolver().openInputStream(u); OutputStream o = new FileOutputStream(out)) {
            if (in == null) throw new IOException("the other app gave no file");
            byte[] buf = new byte[1 << 20];
            long n = 0, shown = 0;
            for (int k; (k = in.read(buf)) > 0; ) {
                if (stop) throw new IOException("cancelled");
                o.write(buf, 0, k);
                if ((n += k) > 16L << 30) throw new IOException("that zip is too large");
                if (size > 0 && n - shown > (8 << 20)) { shown = n; long at = n; UI.post(() -> { if (bar[0] != null) bar[0].setProgress((int) (at * 1000 / size)); }); }
            }
        } catch (IOException | RuntimeException e) {
            out.delete();
            UI.post(() -> { if (d[0] != null && !gone()) d[0].dismiss(); });
            if (stop) UI.post(this::finish);
            else end("Not added", "The zip could not be read (" + e.getMessage() + "). Nothing was added.");
            return null;
        }
        UI.post(() -> { if (d[0] != null && !gone()) d[0].dismiss(); });
        return out;
    }

    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putBoolean("installing", installing);
    }

    @Override protected void onDestroy() {
        stop = true;
        File h = held;
        held = null;
        if (h != null) h.delete();
        super.onDestroy();
    }

    // ---- small parts ----

    /** {display name, size}: each null when the other app does not say */
    private String[] meta(Uri u) {
        String[] out = new String[2];
        try (Cursor c = getContentResolver().query(u, new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                if (!c.isNull(0)) out[0] = c.getString(0);
                if (!c.isNull(1)) out[1] = Long.toString(c.getLong(1));
            }
        } catch (RuntimeException e) { /* a file:// link, or a provider without these columns */ }
        if (out[0] == null && u.getLastPathSegment() != null) out[0] = u.getLastPathSegment();
        return out;
    }

    /** The file's first 8 bytes (fewer when it is shorter), null when it cannot be read */
    private byte[] head(Uri u) {
        try (InputStream in = getContentResolver().openInputStream(u)) {
            if (in == null) return null;
            byte[] b = new byte[8];
            int n = 0;
            for (int k; n < b.length && (k = in.read(b, n, b.length - n)) > 0; ) n += k;
            return java.util.Arrays.copyOf(b, n);
        } catch (IOException | RuntimeException e) { return null; }
    }

    /** The names of a zip's entries, from its directory; null when it is not a zip this app reads */
    private static Collection<String> names(File zip) {
        List<String> out = new ArrayList<>();
        try (java.util.zip.ZipFile z = new java.util.zip.ZipFile(zip)) {
            for (java.util.Enumeration<? extends java.util.zip.ZipEntry> e = z.entries(); e.hasMoreElements(); ) out.add(e.nextElement().getName());
        } catch (IOException | RuntimeException e) { return null; }   // RuntimeException: an entry name that is not UTF-8
        return out;
    }

    private static String[] of(List<String[]> games, String titleId) {
        for (String[] g : games) if (g[0].equalsIgnoreCase(titleId)) return g;
        return null;
    }

    private dev.peanuts.ui.Sheet.Body column() { return new dev.peanuts.ui.Sheet.Body(this); }

    /** A step's dialog: closed by its own Cancel or Back, the page ends and an own copy goes */
    private void show(AlertDialog.Builder d, File zip, boolean own) {
        AlertDialog x = d.create();
        x.setOnDismissListener(v -> { if (moving) { moving = false; return; } if (own) zip.delete(); finish(); });
        x.show();
    }

    /** The end with a sentence: nothing was added */
    private void end(String title, String message) {
        UI.post(() -> {
            if (gone()) { dev.peanuts.ui.Toasts.makeText(getApplicationContext(), message, Toast.LENGTH_LONG).show(); return; }
            dev.peanuts.ui.Feel.refused(this);
            AlertDialog d = new dev.peanuts.ui.Sheet(this).setTitle(title).setMessage(message).setPositiveButton("OK", null).create();
            d.setOnDismissListener(x -> finish());
            d.show();
        });
    }

    private boolean gone() { return isFinishing() || isDestroyed(); }
}
