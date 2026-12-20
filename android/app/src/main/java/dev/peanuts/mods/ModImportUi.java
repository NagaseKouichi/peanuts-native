package dev.peanuts.mods;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Method;
import java.util.Map;

/**
 * "Install mod…" (DESIGN-MODS.md, this task's step 1; dev.peanuts.settings.ModsSection): the system pickers (folder or zip), resolved to a real path exactly as
 * {@code dev.peanuts.ui.LibrarySettings}' own pickers do (a cloud-provider document with no real path is refused with the same wording), then handed
 * to {@link ModImporter} off the UI thread with a progress callback. Request codes and the {@code onActivityResult} hookup live in
 * {@code LibrarySettings} (which already owns that range); this class only does the picking UI and the import work once a path is in hand, so it has
 * no dependency on {@code dev.peanuts.ui} beyond the one small path-resolution call every other picker in this app already makes the same way.
 */
public final class ModImportUi {
    private ModImportUi() {}

    private static final Handler UI = new Handler(Looper.getMainLooper());

    public interface Callback {
        void onDone(boolean ok, String message);
        /** The mod's folder once it is installed, right before onDone (ModCatalogUi writes where it came from beside it) */
        default void installed(File mod) {}
    }

    /** "Install mod…": folder or zip, same two-choice shape as Settings › Library's "Firmware" picker */
    public static void pick(Activity a, String titleId, Runnable onFolder, Runnable onZip) {
        dev.peanuts.ui.Sheet.Body box = new dev.peanuts.ui.Sheet.Body(a);
        android.app.AlertDialog[] d = new android.app.AlertDialog[1];
        box.text("Pick the mod's folder (with romfs/exefs inside, or an Atmosphère-layout folder), or its zip. "
                + "No mod is downloaded or checked against a catalog, only files already on this device are added.");
        box.row(row(a, "📁", "Folder", v -> { d[0].dismiss(); onFolder.run(); }));
        box.row(row(a, "🗜️", "Zip file", v -> { d[0].dismiss(); onZip.run(); }));
        d[0] = sheet(a, "Install mod", box);
        d[0].show();
    }

    public static void pickFolder(Activity a, int request) {
        dev.peanuts.ui.Toasts.makeText(a, "Pick the mod's folder", Toast.LENGTH_LONG).show();
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        i.putExtra(DocumentsContract.EXTRA_INITIAL_URI, Uri.parse("content://com.android.externalstorage.documents/document/primary%3A"));
        a.startActivityForResult(i, request);
    }

    public static void pickZip(Activity a, int request) {
        dev.peanuts.ui.Toasts.makeText(a, "Pick the mod's zip file", Toast.LENGTH_LONG).show();
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("application/zip").addCategory(Intent.CATEGORY_OPENABLE);
        i.putExtra(DocumentsContract.EXTRA_INITIAL_URI, Uri.parse("content://com.android.externalstorage.documents/document/primary%3A"));
        a.startActivityForResult(i, request);
    }

    /** A picked folder's tree result (ACTION_OPEN_DOCUMENT_TREE): resolved to a real path (as every other folder picker in this app does), then
     *  imported directly from there — no separate staging copy for the folder case, since the source is already real files on the device's own
     *  storage and {@link ModImporter} never writes into it. {@code progress} and {@code done} are called on the main thread. */
    public static void importFolder(Activity a, Uri tree, File modsRoot, String titleId, String displayName, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, ProgressUi progress, Callback done) {
        String path = treeToPath(tree);
        if (path == null) { done.onDone(false, path("refused", tree)); return; }
        File staging = new File(path);
        progress.onProgress(0, 0, "Checking free space…");
        ModImportHold.hold(a);   // the process stays while the page goes (ModImportHold)
        // The free-space check walks the whole source tree (ModImporter.freeSpaceProblem → estimateSize), which for a multi-GB romfs mod is real
        // disk I/O: off the UI thread, same as the copy that follows it, never a synchronous stat walk on the main thread
        new Thread(() -> {
            try {
                String problem;
                try { problem = ModImporter.freeSpaceProblem(staging, modsRoot); } catch (RuntimeException e) { problem = "Could not read that folder: " + e; }   // always an end: the section waits for done
                final String fproblem = problem;
                if (fproblem != null) { UI.post(() -> done.onDone(false, fproblem)); return; }
                try { doImport(a, staging, null, modsRoot, titleId, displayName, gameBuilds, gameFiles, false, progress, done); }
                catch (RuntimeException e) { UI.post(() -> done.onDone(false, "Could not install the mod: " + (e.getMessage() == null ? e.toString() : e.getMessage()))); }   // always an end, as for a zip
            } finally {
                UI.post(() -> ModImportHold.release(a));
            }
        }, "peanuts-mod-import").start();
    }

    /** A picked zip's result (ACTION_OPEN_DOCUMENT): a path on local storage is read straight from disk (no copy); anything else (a cloud
     *  provider, an archive app's content provider) is copied into the app's cache first, exactly as {@code LibrarySettings.pickedFirmwareZip}
     *  does for a firmware zip, since the content resolver's stream can only be read once and extraction needs to retry-safe seek in spirit (and,
     *  more simply, so the free-space check below can see the whole file's size before extracting a byte). */
    public static void importZip(Activity a, Uri doc, File modsRoot, String titleId, String displayNameHint, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, ProgressUi progress, Callback done) {
        String local = documentToPath(doc);
        String displayName = displayNameHint != null ? ModImporter.nameFromPickedDisplayName(displayNameHint) : null;
        if (local != null && new File(local).isFile()) { extractAndImport(a, new File(local), null, modsRoot, titleId, displayName, gameBuilds, gameFiles, progress, done); return; }
        progress.onProgress(0, 0, "Copying the zip…");
        ModImportHold.hold(a);
        new Thread(() -> {
            File tmp = new File(a.getCacheDir(), "mod_import_" + System.nanoTime() + ".zip");
            try { copy(a, doc, tmp, modsRoot, titleId, displayName, gameBuilds, gameFiles, progress, done); }
            finally { UI.post(() -> ModImportHold.release(a)); }   // after copy's own post: the extraction holds before this lets go
        }, "peanuts-mod-copy").start();
    }

    private static void copy(Activity a, Uri doc, File tmp, File modsRoot, String titleId, String displayName, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, ProgressUi progress, Callback done) {
        try (InputStream in = a.getContentResolver().openInputStream(doc); OutputStream o = new java.io.FileOutputStream(tmp)) {
            if (in == null) throw new IOException("the picker gave no file");
            byte[] buf = new byte[1 << 20]; int n; long total = 0;
            while ((n = in.read(buf)) > 0) { o.write(buf, 0, n); total += n; if (total > 16L << 30) throw new IOException("that zip is too large"); }
        } catch (IOException e) {
            tmp.delete();
            UI.post(() -> done.onDone(false, "Could not copy the zip: " + e.getMessage()));
            return;
        }
        UI.post(() -> extractAndImport(a, tmp, tmp, modsRoot, titleId, displayName, gameBuilds, gameFiles, progress, done));
    }

    /** A zip that is a file already (Add mod: the shared file where it lies, or its copy in the cache, then own: deleted after), as importZip goes on with it. Main thread */
    public static void importZipFile(Activity a, File zip, boolean own, File modsRoot, String titleId, String displayNameHint, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, ProgressUi progress, Callback done) {
        String displayName = displayNameHint != null ? ModImporter.nameFromPickedDisplayName(displayNameHint) : null;
        extractAndImport(a, zip, own ? zip : null, modsRoot, titleId, displayName, gameBuilds, gameFiles, progress, done);
    }

    /** A picked document's path on this device's storage, or null (a cloud provider, an app's own provider): read in place, no copy */
    public static String localPath(android.content.Context c, Uri doc) {
        String p = documentToPath(doc);
        if (p != null || !"content".equals(doc.getScheme()) || !android.provider.MediaStore.AUTHORITY.equals(doc.getAuthority())) return p;   // another app's provider could name any path, the app's own files too
        // a media item (Downloads, Files: content://media/...) names its file in _data, which this app may read with its storage access: a 4 GB zip is not copied
        try (android.database.Cursor q = c.getContentResolver().query(doc, new String[] {android.provider.MediaStore.MediaColumns.DATA}, null, null, null)) {
            return q != null && q.moveToFirst() && !q.isNull(0) && q.getString(0).startsWith("/") ? q.getString(0) : null;
        } catch (RuntimeException e) { return null; }   // a provider without _data
    }

    private static void extractAndImport(Activity a, File zipFile, File deleteAfter, File modsRoot, String titleId, String displayName, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, ProgressUi progress, Callback done) {
        String problem = sizeProblem(zipFile, modsRoot);
        if (problem != null) { if (deleteAfter != null) deleteAfter.delete(); done.onDone(false, problem); return; }
        ModImportHold.hold(a);
        new Thread(() -> {
            File staging = new File(a.getCacheDir(), "mod_stage_" + System.nanoTime());
            staging.mkdirs();
            try {
                // a mod with a mod kit: its kit first, so a question about it comes before the minutes the files take
                dev.peanuts.build.ModKits.Mod kitMod = dev.peanuts.build.ModKits.of(a, titleId, names(zipFile));
                ModPort port = kitMod == null ? null : dev.peanuts.ui.ModKitGet.port(a, kitMod, s -> UI.post(() -> progress.onProgress(0, 0, s)));
                // How far: the zip's own bytes read, of its size (the bytes written are the files' full sizes, which went past 100 % of the zip's)
                long[] read = {0};
                try (InputStream in = new java.io.FilterInputStream(new FileInputStream(zipFile)) {
                    @Override public int read() throws IOException { int b = super.read(); if (b >= 0) read[0]++; return b; }
                    @Override public int read(byte[] b, int off, int len) throws IOException { int n = super.read(b, off, len); if (n > 0) read[0] += n; return n; }
                }) {
                    ModImporter.Progress p = throttled(progress);
                    ModImporter.extractZip(in, staging, zipFile.length(), (done2, total, name) -> p.onProgress(Math.min(read[0], total), total, name));
                }
                doImport(a, staging, port, modsRoot, titleId, displayName, gameBuilds, gameFiles, true, progress, done);
            } catch (dev.peanuts.ui.ModKitGet.NoKit e) {
                ModImporter.deleteTree(staging);
                UI.post(() -> done.onDone(false, e.getMessage()));
            } catch (IOException | RuntimeException e) {
                // RuntimeException: ZipInputStream throws IllegalArgumentException at an entry whose name is not UTF-8 (a zip made on Windows with names in
                // another code page); uncaught it ended this thread without an end, and the section showed "Installing a mod" until the app was closed
                ModImporter.deleteTree(staging);
                UI.post(() -> done.onDone(false, "Could not extract the zip: " + (e.getMessage() == null ? e.toString() : e.getMessage())));
            } finally {
                if (deleteAfter != null) deleteAfter.delete();
                UI.post(() -> ModImportHold.release(a));
            }
        }, "peanuts-mod-extract").start();
    }

    /** A rough pre-check for the zip case: the zip's own compressed size plus 3x headroom for uncompressed romfs content (a loose multiplier —
     *  the exact uncompressed size is only known entry by entry during extraction, and {@code ZipFile} central-directory sizes are good enough
     *  here, so this stays simple rather than opening the whole archive twice) against the mods volume's free space */
    private static String sizeProblem(File zip, File modsRoot) {
        long need = zip.length() * 3;
        File probe = modsRoot;
        while (probe != null && !probe.exists()) probe = probe.getParentFile();
        long free = probe == null ? Long.MAX_VALUE : probe.getUsableSpace();
        if (free >= need) return null;
        return "This zip may need more space to extract than is free on this device. Free up space, or import a smaller mod.";
    }

    /** Already off the UI thread (called from {@code importFolder}'s or {@code extractAndImport}'s own worker thread): the import itself, plus the
     *  staging cleanup and the result callback, so every import path reports the same "Installed <name>" / "<error>" wording */
    private static void doImport(Activity a, File staging, ModPort kit, File modsRoot, String titleId, String displayName, Map<String, String> gameBuilds, ModPort.GameFiles gameFiles, boolean deleteStagingAfter, ProgressUi progress, Callback done) {
        ModPort port = kit;   // a zip's, got before it was extracted
        ModImporter.Result r = null;
        String replaced = null;
        try {
            File root = port == null ? ModImporter.root(staging, titleId) : null;
            dev.peanuts.build.ModKits.Mod kitMod = root == null ? null : dev.peanuts.build.ModKits.of(a, titleId, root);
            if (kitMod != null) port = dev.peanuts.ui.ModKitGet.port(a, kitMod, s -> UI.post(() -> progress.onProgress(0, 0, s)));
            else if (root != null) r = converted(a, titleId, root);
        } catch (dev.peanuts.ui.ModKitGet.NoKit e) { r = ModImporter.Result.fail(e.getMessage()); }
        if (r == null) r = ModImporter.importFrom(staging, modsRoot, titleId, displayName, gameBuilds, port == null ? null : java.util.Collections.singletonList(port), gameFiles, throttled(progress));
        if (deleteStagingAfter) ModImporter.deleteTree(staging);
        String name = r.modName;
        // installed with a record (its kit's, or the one of a port's install it was picked as): the same mod added before (before mod kits, as it is, or once
        // more) gives way to this one, which takes its place (PortInstall.merge)
        PortInstall.Receipt rc = r.ok ? PortInstall.receipt(new File(ModStore.gameDir(modsRoot, titleId), r.modName)) : null;
        dev.peanuts.build.ModKits.Mod km = null;
        if (rc != null) for (dev.peanuts.build.ModKits.Mod k : dev.peanuts.build.ModKits.mods(a, titleId)) if (k.port.equals(rc.port)) km = k;
        if (km != null) {
            dev.peanuts.build.ModKits.Mod k = km;
            PortInstall.Merged merged = new PortInstall.Merged();
            try { PortInstall.merge(modsRoot, titleId, k.port, k.name, k::is, r.modName, merged); }
            catch (IOException | RuntimeException e) {
                // the new one is installed either way: say what was done before the stop (the old one gone, the new one's folder renamed)
                android.util.Log.w("peanuts", "mods: " + k.name + ": the one added before not replaced: " + e);
                File game = ModStore.gameDir(modsRoot, titleId), renamed = new File(game, ModStore.sanitizeName(k.name));
                if (merged.keep != null && !new File(game, merged.keep).isDirectory() && renamed.isDirectory()) merged.keep = renamed.getName();
            }
            if (merged.keep != null) name = merged.keep;
            if (!merged.gone.isEmpty()) replaced = merged.gone.get(merged.gone.size() - 1);
        }
        ModImporter.Result end = r;
        String installed = name, took = replaced;
        ModStore.Mod now = end.ok ? ModStore.read(new File(ModStore.gameDir(modsRoot, titleId), name)) : null;
        boolean off = now != null && !now.enabled;   // as the one it took the place of was
        String with = rc == null || rc.version.isEmpty() ? "" : " with mod kit " + rc.version;
        // installed on (ModImporter); a code mod's build is started by the section that asked for the install, which shows it
        if (end.ok) { File dir = new File(ModStore.gameDir(modsRoot, titleId), installed); UI.post(() -> done.installed(dir)); }
        UI.post(() -> done.onDone(end.ok, end.ok ? "Installed " + installed + with + (off ? ". It is off, as the one added before was." : ". It is on from the game's next start.")
                + (took != null ? " It took the place of " + (took.equals(installed) ? "the one added before." : took + ".") : "")
                + (ModStore.KIND_CODE.equals(end.kind) ? " Its code needs a build with mods, which starts by itself: the Mods section shows how far it is." : "") : end.error));
    }

    /**
     * A folder that is a port's install as an app before mod kits left it (a mod's own folder: mod.json beside its romfs, named as a mod kit's mod, no record, no
     * code), picked in place of the mod's download: no kit can convert it, and added it would be one more copy that never updates. Its refusal; null when the
     * folder is not such a one
     */
    private static ModImporter.Result converted(Activity a, String titleId, File root) {
        ModStore.Mod m = new File(root, "mod.json").isFile() && PortInstall.receipt(root) == null ? ModStore.read(root) : null;
        if (m == null || m.hasCode()) return null;
        for (dev.peanuts.build.ModKits.Mod k : dev.peanuts.build.ModKits.mods(a, titleId))
            if (PortInstall.named(m.name, k.name)) return ModImporter.Result.fail("This folder is " + k.name + " as an earlier Peanuts Native converted it, not its download, "
                    + "so its mod kit cannot update it. Add the download from the mod's own site, its zip or the folder it unpacks to. Nothing was installed.");
        return null;
    }

    /** The names of a zip's entries, from its directory alone; none when it cannot be read that way (the mod is then known once it is extracted) */
    private static java.util.Collection<String> names(File zip) {
        java.util.List<String> out = new java.util.ArrayList<>();
        try (java.util.zip.ZipFile z = new java.util.zip.ZipFile(zip)) { for (java.util.Enumeration<? extends java.util.zip.ZipEntry> e = z.entries(); e.hasMoreElements(); ) out.add(e.nextElement().getName()); }
        catch (IOException | RuntimeException e) { out.clear(); }
        return out;
    }

    public interface ProgressUi { void onProgress(long bytesDone, long total, String currentFile); }

    /**
     * progress on the main thread, at most five times a second. The importer reports every 64 KiB of a zip and every file of a copy: 26,000 messages for a
     * 1.7 GB mod, each of which made the section read the mods' folders and build its rows again on the main thread. Called from the one worker thread of an import
     */
    private static ModImporter.Progress throttled(ProgressUi progress) {
        long[] last = {0};
        return (bytesDone, total, name) -> {
            long now = android.os.SystemClock.uptimeMillis();
            if (now - last[0] < 200) return;
            last[0] = now;
            UI.post(() -> progress.onProgress(bytesDone, total, name));
        };
    }

    /**
     * Takes away what an import that did not end left in the app's cache: a copied zip (mod_import_*.zip) and an extracted one (mod_stage_*), GBs each for a
     * large mod, which nothing else removes when the process ended in the middle. Lists on the caller's thread and deletes on its own; only to be called while
     * no import runs (dev.peanuts.settings.ModsSection: once per process, before its first import can start)
     */
    public static void sweepStaging(android.content.Context c) {
        long dayAgo = System.currentTimeMillis() - 24 * 3600_000L;
        // a shared zip's copy may be in use by Add mod's question on another page: it goes when a day old
        File[] left = c.getCacheDir().listFiles((d, n) -> n.startsWith("mod_stage_") || n.startsWith("mod_import_") || n.startsWith("mod_share_") && new File(d, n).lastModified() < dayAgo);
        if (left == null || left.length == 0) return;
        new Thread(() -> { for (File f : left) ModImporter.deleteTree(f); }, "peanuts-mod-sweep").start();
    }

    // ---- the one path-resolution call every picker in this app makes (dev.nxnative.android.PathUtil, package-private upstream), reached the same
    // way dev.peanuts.ui.Upstream does, so this package needs no cross-package access to dev.peanuts.ui.Upstream for just these two calls ----

    private static String treeToPath(Uri u) { return path("treeToPath", u); }
    private static String documentToPath(Uri u) { return path("documentToPath", u); }

    private static String path(String method, Uri u) {
        try {
            Method m = Class.forName("dev.nxnative.android.PathUtil").getDeclaredMethod(method, Uri.class);
            m.setAccessible(true);
            return (String) m.invoke(null, u);
        } catch (ReflectiveOperationException e) {
            return null;
        }
    }

    // ---- tiny dialog bits (PUi lives in dev.peanuts.ui and this package deliberately does not depend on it) ----

    private static android.widget.LinearLayout row(Activity a, String emoji, String label, android.view.View.OnClickListener l) {
        android.widget.LinearLayout r = new android.widget.LinearLayout(a);
        r.setOrientation(android.widget.LinearLayout.HORIZONTAL);
        r.setPadding(0, 24, 0, 8);
        r.setClickable(true);
        r.setOnClickListener(l);
        android.widget.TextView t = new android.widget.TextView(a);
        t.setText(emoji + "  " + label);
        t.setTextSize(16);
        r.addView(t);
        return r;
    }

    private static android.app.AlertDialog sheet(Activity a, String title, android.view.View content) {
        return new dev.peanuts.ui.Sheet(a).setTitle(title).setView(content).setNegativeButton("Cancel", null).create();
    }
}
