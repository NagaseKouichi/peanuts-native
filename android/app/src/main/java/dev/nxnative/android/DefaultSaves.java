package dev.nxnative.android;
// PEANUTS: new file. Settings › Library › Saves folder (dev.peanuts.folders.FolderKinds.SAVES, PeanutsPrefs.saveDir): one folder that holds every game's save,
// <folder>/<title ID> (issue #1270), so a sync app such as Syncthing can reach them. It lives in this package because SaveStore is package-private.

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * The saves when Settings › Library › Saves folder changes. Each game without a save folder of its own (Folders) has its save copied from where it played
 * until now into where it plays from now on: the main save, its device save (&lt;save&gt;_device) and the other users' saves (&lt;save&gt;_user_&lt;uid&gt;).
 * A game's folder in the saves folder is named after its title ID alone, so its device and user saves sit beside it under the same name on every device.
 * <ul>
 * <li>Nothing is ever deleted or moved, and nothing is overwritten unasked: the old folder stays as it was. A game whose new place holds a save already
 *     (a folder a sync app filled from another device, the app's own save from before the folder was set when it is turned off, a folder's from its last use)
 *     has the two compared file by file (SaveCompare): the same save is just said; two that differ are always asked about (ask), whatever their file times
 *     say (a folder another app writes can keep old times: issue #571). The save a copy goes over is backed up first.</li>
 * <li>Each part is copied into a staging folder beside it, checked (every file's size and SHA-256), and renamed into place; the main save last, as its
 *     appearing is what makes the new place the game's save ({@link SavesFolder#pick}).</li>
 * <li>Under the save's lock: a game that runs (or a backup or restore of it) stops the change before anything is copied, and the setting goes back to what
 *     it was. So does a copy that fails, and so does a saves folder that is out of reach (no All files access, an SD card that is out, a game's folder in it
 *     gone): no game is ever left playing an older or an empty save while its own is somewhere else.</li>
 * <li>A game that played from the saves folder (or was copied into it) is remembered (lives): from then on its folder there that is gone stops its start, as
 *     a picked save folder that is gone does, instead of the app's older copy playing.</li>
 * </ul>
 */
public final class DefaultSaves {
    private DefaultSaves() {}

    /** Ends the sentence of a refused start (GameActivity.saveDir) */
    static final String NOT_STARTED = "The game was not started, so it does not start on an older save or a new empty one.";
    /** Ends the sentence of a refused change (copyAll, FolderKinds.SAVES) */
    public static final String NOT_CHANGED = "The saves folder was not changed.";

    // ---- the games that live in the saves folder ----

    /** Where it is kept that a game lives in a saves folder: &lt;app storage&gt;/saves-folder/&lt;ID&gt;, holding that folder's path. In the app's storage, so a
     *  saves folder that is gone, or a game's folder in it, is told from one that never held the game; a file, so the game's own process writes it too */
    private static File record(Context c, String id) { return new File(new File(AppStorage.root(c), "saves-folder"), id.toUpperCase(Locale.ROOT)); }

    private static String norm(String root) {
        String s = root.trim();
        while (s.length() > 1 && s.endsWith("/")) s = s.substring(0, s.length() - 1);
        return s;
    }

    /** Whether the game lives in this saves folder: it played from it, or its save was copied into it */
    static boolean lives(Context c, String id, String root) {
        if (root == null || root.isEmpty()) return false;
        try {
            return norm(new String(Files.readAllBytes(record(c, id).toPath()), StandardCharsets.UTF_8)).equals(norm(root));
        } catch (IOException e) {
            return false;
        }
    }

    /** The game lives in this saves folder from now on (null: in none) */
    static void lives(Context c, String id, String root, boolean yes) {
        File f = record(c, id);
        if (!yes) { if (lives(c, id, root)) f.delete(); return; }
        File p = f.getParentFile(), tmp = new File(p, "." + f.getName() + ".tmp");
        try {
            if (!p.isDirectory() && !p.mkdirs()) throw new IOException("cannot create " + p);
            Files.write(tmp.toPath(), norm(root).getBytes(StandardCharsets.UTF_8));
            if (!tmp.renameTo(f)) throw new IOException("cannot rename " + tmp);
        } catch (IOException e) {
            android.util.Log.w("nxnative", id + ": cannot note that its save lives in " + root + ": " + e.getMessage());
        }
    }

    /** A game's start played this save folder (GameActivity.saveDir): noted when it is the game's folder in the saves folder */
    static void played(Context c, String id, File dir) {
        String root = dev.peanuts.PeanutsPrefs.saveDir(c);
        if (root != null && !root.isEmpty() && SaveStore.same(dir, SavesFolder.folderIn(new File(root), id))) lives(c, id, root, true);
    }

    /** The games noted as living in this saves folder */
    private static List<String> living(Context c, String root) {
        List<String> out = new ArrayList<>();
        String[] l = new File(AppStorage.root(c), "saves-folder").list();
        if (l != null) for (String n : l) if (SavesFolder.idOf(n) != null && lives(c, n, root)) out.add(n);
        return out;
    }

    /** The saves folder turned off without a copy (Turn off anyway, FolderKinds.SAVES): no game lives in it any more; set again, its saves are compared */
    public static void forget(Context c, String root) {
        for (String id : living(c, root)) lives(c, id, root, false);
    }

    // ---- out of reach ----

    /**
     * Why the saves folder cannot be used now, null when it can (or none is set): the app lost All files access, or the folder is gone (an SD card that is
     * out, a folder renamed or moved). One sentence for a game's start (with NOT_STARTED), the launcher's card, Turn off and Pick another (with NOT_CHANGED)
     */
    public static String unreachable(Context c, String root) {
        return SavesFolder.unreachable(root, android.os.Environment.isExternalStorageManager(), AppStorage.root(c));
    }

    /** Why this game's save cannot be used: it lives in the saves folder, and its folder there is gone. Null when it can (or does not live there) */
    static String gameGone(Context c, String root, String id) {
        if (root == null || root.isEmpty() || Prefs.folder(c, "save_" + id) != null) return null;
        return SavesFolder.gameGone(new File(root), id, lives(c, id, root), () -> nameOf(c, id));
    }

    /** unreachable, else the first game that lives in the folder and whose folder in it is gone (Turn off and Pick another refuse with it) */
    public static String outOfReach(Context c, String root) {
        String why = unreachable(c, root);
        if (why != null) return why;
        if (root == null) return null;
        for (String id : living(c, root)) { why = gameGone(c, root, id); if (why != null) return why; }
        return null;
    }

    /** A game's name for a sentence: the game list's, else its profile's, else its title ID */
    static String nameOf(Context c, String id) {
        for (Game g : Game.load(c)) if (g.titleId.equalsIgnoreCase(id) && g.name != null && !g.name.isEmpty()) return g.name;
        for (Profile p : Profile.all()) if (p.titleId.equalsIgnoreCase(id) && p.name != null && !p.name.isEmpty()) return p.name;
        return id;
    }

    /**
     * A game whose folder in the saves folder is gone (gameGone, the launcher's card): its folder made again there, with the app's own copy in it when the app
     * has one (copied and checked as every copy is), so the game plays from the saves folder again. The app's copy stays as it is
     */
    static void refill(Activity a, String id, Runnable done) {
        AlertDialog wait = new dev.peanuts.ui.Sheet(a).setTitle("Saves folder").setMessage("Copying the save").setCancelable(false).show();
        new Thread(() -> {
            String err = null;
            try {
                String root = dev.peanuts.PeanutsPrefs.saveDir(a);
                String why = unreachable(a, root);
                if (why != null) throw new IOException(why);
                File app = AppStorage.appSave(a, id), dst = SavesFolder.folderIn(new File(root), id);
                if (dst.isDirectory()) return;   // back already
                try (SaveStore.Lock ls = SaveStore.lock(app); SaveStore.Lock ld = SaveStore.lock(dst)) {
                    for (Map.Entry<String, File> u : UserSaveDirs.others(app).entrySet())
                        SavesFolder.copyPart(u.getValue(), new File(dst.getPath() + SaveStore.USER_SUFFIX + u.getKey()));
                    SavesFolder.copyPart(SaveStore.device(app), SaveStore.device(dst));
                    SavesFolder.copyPart(app, dst);
                    if (!dst.isDirectory() && !dst.mkdirs()) throw new IOException("cannot create " + dst);
                }
            } catch (IOException | RuntimeException x) {
                err = x.getMessage();
            } finally {
                String e = err;
                a.runOnUiThread(() -> {
                    try { wait.dismiss(); } catch (RuntimeException x) { /* the activity went */ }
                    if (e != null && !a.isFinishing() && !a.isDestroyed())
                        new dev.peanuts.ui.Sheet(a).setTitle("Saves folder").setMessage("The save was not copied: " + e).setPositiveButton("OK", null).show();
                    done.run();
                });
            }
        }, "nx-save-folder-refill").start();
    }

    // ---- a change of the saves folder ----

    /** Where a game's default save is with this saves folder root (null: the app's storage), as AppStorage.save decides it */
    private static File placeFor(Activity a, String root, String id) {
        File app = AppStorage.appSave(a, id);
        if (root == null) return app;
        return SavesFolder.pick(app, SavesFolder.folderIn(new File(root), id), lives(a, id, root));
    }

    /** The target for a game in a root: the folder itself, whether or not it holds a save */
    private static File targetFor(Context a, String root, String id) {
        return root == null ? AppStorage.appSave(a, id) : SavesFolder.folderIn(new File(root), id);
    }

    /** Whether a picked folder looks like one game's save rather than the folder that holds them (a title ID, or a device or user save of one) */
    public static String refuse(String path) {
        String n = new File(path).getName();
        if (SavesFolder.idOf(n) != null || n.endsWith(SaveStore.DEVICE_SUFFIX) || n.contains(SaveStore.USER_SUFFIX))
            return "That looks like one game's save folder. Pick the folder that should hold every game's save (an empty folder such as \"Switch saves\"): "
                    + "each game gets a folder of its own inside it.";
        return null;
    }

    /** The games whose default save the change concerns, by title ID with their names: the added games, the profiles' names for the others, and every
     *  game's folder in either place, less the games with a save folder of their own */
    private static Map<String, String> games(Activity a, String from, String to) {
        Map<String, String> ids = new LinkedHashMap<>();
        for (Game g : Game.load(a)) ids.put(g.titleId.toUpperCase(Locale.ROOT), g.name);
        List<File> roots = new ArrayList<>();
        roots.add(new File(AppStorage.root(a), "saves"));
        if (from != null) roots.add(new File(from));
        if (to != null) roots.add(new File(to));
        Map<String, String> profiles = new java.util.HashMap<>();
        for (Profile p : Profile.all()) profiles.put(p.titleId.toUpperCase(Locale.ROOT), p.name);
        for (File r : roots) {
            String[] l = r.list();
            if (l != null) for (String n : l) {
                String id = SavesFolder.idOf(n);
                if (id != null && new File(r, n).isDirectory()) ids.putIfAbsent(id, profiles.get(id));
            }
        }
        ids.keySet().removeIf(id -> Prefs.folder(a, "save_" + id) != null);
        return ids;
    }

    /** A game's name for the summary: its name, else its title ID */
    private static String label(Map.Entry<String, String> e) { return e.getValue() != null && !e.getValue().isEmpty() ? e.getValue() : e.getKey(); }

    private static String where(String root) { return root != null ? root : "the app's storage"; }

    /**
     * The saves folder goes from {@code from} to {@code to} (either null: the app's storage): every game's save copied across (see the class comment), then a
     * summary, then a question for each game whose two saves differ (ask). The change takes effect only after the last answer: until then the setting
     * (the caller keeps {@code from} stored meanwhile) and the records of where each game lives stay as they were, so a game started in between plays where
     * it did. {@code after} runs on the UI thread once it is all closed: true when the saves are in place (the caller makes the change; the records are
     * written here first), false when a game ran, a copy failed, the old folder is out of reach or the launcher's screen went away before the last answer
     * (the caller keeps {@code from}; the copies made so far stay, and the next try compares them again). The same folder picked again (Pick another) keeps
     * {@code from}: each game is found where it plays now (placeFor), so a game that lives in the folder has nothing to copy, and a game whose folder there
     * is gone stops it (outOfReach); the saves still only in the app's storage are copied in
     */
    public static void changed(Activity a, String from, String to, java.util.function.Consumer<Boolean> after) {
        AlertDialog wait = new dev.peanuts.ui.Sheet(a).setTitle("Saves folder").setMessage("Copying the saves").setCancelable(false).show();
        new Thread(() -> {
            Result r = copyAll(a, from, to);
            a.runOnUiThread(() -> {
                try { wait.dismiss(); } catch (RuntimeException e) { /* the activity went */ }
                java.util.function.Consumer<Boolean> fin = ok -> { if (ok) commit(a, from, to, r.ids); after.accept(ok); };
                boolean ok = r.stop == null;
                if (gone(a)) { fin.accept(false); return; }
                summary(a, to, r).setPositiveButton("OK", null)
                        .setOnDismissListener(x -> { if (ok && !r.differ.isEmpty()) ask(a, from, to, new ArrayList<>(r.differ), new ArrayList<>(), fin); else fin.accept(ok); }).show();
            });
        }, "nx-save-folder").start();
    }

    /** The launcher's screen went away (finishing, or destroyed: recreated for a theme, a controller, another display): no question can be shown on it */
    private static boolean gone(Activity a) { return a.isFinishing() || a.isDestroyed(); }

    /** After the last answer: the games whose save is in the new folder live there now; none lives in the old one any more (turned off, or another folder) */
    private static void commit(Context c, String from, String to, java.util.Set<String> ids) {
        for (String id : ids) {
            if (from != null) lives(c, id, from, false);
            if (to != null && SavesFolder.holds(targetFor(c, to, id))) lives(c, id, to, true);
        }
    }

    /**
     * One question for each game whose two saves differ: both times, the newer one's button first, and what happens to the other. The one played until now is
     * copied over the one in the new place (SaveStore.restore: the one there is backed up first, the game's Saves tab › Restore saves lists it, and the copy is
     * checked file by file before it is swapped in), or the one in the new place stays and plays. Either way the save played until now stays where it was
     */
    private static void ask(Activity a, String from, String to, List<Differ> left, List<Differ> copy, java.util.function.Consumer<Boolean> after) {
        if (left.isEmpty()) { if (copy.isEmpty()) after.accept(true); else copyChosen(a, copy, after); return; }
        if (gone(a)) { after.accept(false); return; }   // (a dialog on a screen that went away is never answered: nothing is changed, the next try asks again)
        Differ d = left.remove(0);
        boolean tie = d.from == d.there, fromNewer = d.from > d.there;
        // the two times and what is safe in the message, the long part behind Details: on a 1080p landscape screen all of it ran below the buttons
        StringBuilder s = new StringBuilder(d.label).append(" has a different save in each place.\n\n")
                .append("Played until now, in ").append(where(from)).append(": saved ").append(when(d.from)).append(fromNewer ? " (newer)" : "").append('\n')
                .append("In ").append(where(to)).append(": saved ").append(when(d.there)).append(!tie && !fromNewer ? " (newer)" : "")
                .append("\n\nThe one you keep plays. Nothing is deleted: a save copied over is backed up first.");
        StringBuilder more = new StringBuilder("The times come from the save's files, and a folder that another app or a sync app writes can keep old times, so check them.")
                .append("\n\nKeep the one played until now: it is copied into ").append(where(to))
                .append(", and the one there is backed up first (the game's Saves tab › Restore saves lists it).")
                .append("\nKeep the one in ").append(where(to)).append(": nothing is copied.")
                .append("\n\nEither way, the save in ").append(where(from)).append(" stays as it is.");
        Runnable keepFrom = () -> { copy.add(d); ask(a, from, to, left, copy, after); }, keepThere = () -> ask(a, from, to, left, copy, after);
        dev.peanuts.ui.Sheet b = Ui.explain(a, "Two different saves", s, more);
        b.setCancelable(false);
        if (tie) {
            b.setPositiveButton("Keep the one played until now", (x, w) -> keepFrom.run()).setNegativeButton("Keep the one there", (x, w) -> keepThere.run());
        } else {
            b.setPositiveButton("Keep the newer one", (x, w) -> (fromNewer ? keepFrom : keepThere).run())
                    .setNegativeButton("Keep the older one", (x, w) -> (fromNewer ? keepThere : keepFrom).run());
        }
        b.show();
    }

    private static void copyChosen(Activity a, List<Differ> copy, java.util.function.Consumer<Boolean> after) {
        AlertDialog wait = new dev.peanuts.ui.Sheet(a).setTitle("Saves folder").setMessage("Copying the saves you chose").setCancelable(false).show();
        new Thread(() -> {
            List<String> done = new ArrayList<>(), failed = new ArrayList<>();
            for (Differ o : copy) {
                try {
                    File bk = backupsFor(a, o.id);
                    for (File[] p : o.pairs) {
                        String st = SaveUi.stamp();
                        if (SaveStore.accountOnly(p[1])) { try (SaveStore.Lock l = SaveStore.lock(o.base)) { SaveStore.restore(p[0], p[1], bk, st); } }   // another user's: the game's lock too (UserSaves.locked)
                        else SaveStore.restore(p[0], p[1], bk, st);
                    }
                    done.add(o.label);
                } catch (IOException | RuntimeException x) {
                    failed.add(o.label + " (" + x.getMessage() + ")");
                }
            }
            a.runOnUiThread(() -> {
                try { wait.dismiss(); } catch (RuntimeException e) { /* the activity went */ }
                boolean ok = failed.isEmpty();   // a failed copy leaves the setting as it was (SaveStore.restore refuses, on purpose, a save without its device save over one with it)
                if (gone(a)) { after.accept(false); return; }
                StringBuilder s = new StringBuilder();
                if (!done.isEmpty()) s.append("Copied: ").append(String.join(", ", done)).append(". The save that was there is backed up: the game's Saves tab › Restore saves lists it.");
                if (!failed.isEmpty()) s.append(s.length() > 0 ? "\n\n" : "").append("Not copied: ").append(String.join("; ", failed))
                        .append(". ").append(NOT_CHANGED).append(" The one played until now is still where it was, and plays.");
                new dev.peanuts.ui.Sheet(a).setTitle("Saves folder").setMessage(s).setPositiveButton("OK", null).setOnDismissListener(x -> after.accept(ok)).show();
            });
        }, "nx-save-folder-chosen").start();
    }

    /** Where a game's backups go (the Saves tab's: SaveUi.target), the app's own backups folder for a title without a game card */
    private static File backupsFor(Activity a, String id) {
        for (Game g : Game.load(a)) if (g.titleId.equalsIgnoreCase(id)) return SaveUi.target(a, g);
        return SaveZip.appBackups(AppStorage.root(a), id);
    }

    static String when(long t) {
        return t <= 0 ? "never" : new java.text.SimpleDateFormat("d MMM yyyy, HH:mm", Locale.getDefault()).format(new java.util.Date(t));
    }

    /** Title ID folders in a saves folder (its Settings row's line), without looking inside them */
    public static int count(String root) {
        String[] l = root == null ? null : new File(root).list();
        int n = 0;
        if (l != null) for (String s : l) if (SavesFolder.idOf(s) != null) n++;
        return n;
    }

    private static final class Result {
        final List<String> copied = new ArrayList<>(), same = new ArrayList<>();
        final List<Differ> differ = new ArrayList<>();
        final java.util.Set<String> ids = new java.util.LinkedHashSet<>();   // the games the change concerns (commit)
        String stop;   // why nothing was changed: the old folder is out of reach, a game runs, or a copy failed
    }

    /** A game whose two places hold different saves: the pairs (played until now, there) that differ, and the newest file time of each side */
    private static final class Differ {
        final String id, label;
        final File base;   // the game's save in the new place (its lock covers another user's save there)
        final List<File[]> pairs = new ArrayList<>();
        long from, there;
        Differ(String id, String label, File base) { this.id = id; this.label = label; this.base = base; }
    }

    private static Result copyAll(Activity a, String from, String to) {
        Result r = new Result();
        // the old folder out of reach: nothing could be copied from it, and the app's older copies would play (or be copied into the new folder) in its place
        if (from != null) { String why = outOfReach(a, from); if (why != null) { r.stop = why + " " + NOT_CHANGED; return r; } }
        if (to != null && !android.os.Environment.isExternalStorageManager() && !SaveStore.inside(new File(to), AppStorage.root(a))) {
            r.stop = "The app needs All files access to copy the saves into " + to + " and play them from there. Allow it (Settings › Library › Allow file access), "
                    + "then pick the folder again. " + NOT_CHANGED;
            return r;
        }
        Map<String, String> ids = games(a, from, to);
        // a game that runs stops the change before anything is copied
        for (Map.Entry<String, String> e : ids.entrySet()) {
            File src = placeFor(a, from, e.getKey());
            if (SaveStore.inUse(src)) { r.stop = label(e) + " is running, or a backup or restore of its save is: stop it first. " + NOT_CHANGED; return r; }
        }
        for (Map.Entry<String, String> e : ids.entrySet()) {
            File src = placeFor(a, from, e.getKey()), dst = targetFor(a, to, e.getKey());
            if (SaveStore.same(src, dst) || !SavesFolder.holds(src)) continue;   // nothing to copy
            if (SavesFolder.holds(dst)) {   // never over a save here: compared part by part, and a part that differs is asked about (ask)
                try {
                    compare(e, src, dst, r);
                } catch (IOException | RuntimeException x) {
                    r.stop = label(e) + "'s two saves could not be compared (" + x.getMessage() + "). " + NOT_CHANGED;
                    return r;
                }
                continue;
            }
            try (SaveStore.Lock ls = SaveStore.lock(src); SaveStore.Lock ld = SaveStore.lock(dst)) {
                for (Map.Entry<String, File> u : UserSaveDirs.others(src).entrySet())
                    SavesFolder.copyPart(u.getValue(), new File(dst.getPath() + SaveStore.USER_SUFFIX + u.getKey()));
                SavesFolder.copyPart(SaveStore.device(src), SaveStore.device(dst));
                SavesFolder.copyPart(src, dst);   // last: the main save appearing makes this the game's save
                r.copied.add(label(e));
            } catch (IOException | RuntimeException x) {
                r.stop = "Copying " + label(e) + "'s save failed (" + x.getMessage() + "). " + NOT_CHANGED + " What was copied stays in " + dst.getParent() + ".";
                return r;
            }
        }
        r.ids.addAll(ids.keySet());   // where each game lives is written only after the last answer (commit)
        return r;
    }

    /**
     * A game whose new place holds a save: each part compared on its own (the game's save with its device save, and each other user's). A part the new place
     * lacks is copied there (never over one); a part that is the same is left; a part that differs goes into the question (Differ), whatever the file times say
     */
    private static void compare(Map.Entry<String, String> e, File src, File dst, Result r) throws IOException {
        if (SaveStore.pending(src) || SaveStore.pending(dst))
            throw new IOException("a restore of its save was not finished: start the game once, which finishes it, then try again");
        Differ d = new Differ(e.getKey(), label(e), dst);
        boolean copied = false;
        if (SaveMigrate.hasSave(src)) {
            if (!SaveMigrate.hasSave(dst)) {
                try (SaveStore.Lock ls = SaveStore.lock(src); SaveStore.Lock ld = SaveStore.lock(dst)) {
                    SavesFolder.copyPart(SaveStore.device(src), SaveStore.device(dst));
                    SavesFolder.copyPart(src, dst);
                }
                copied = true;
            } else if (!SaveCompare.same(src, dst)) {
                d.pairs.add(new File[] {src, dst});
                d.from = SaveCompare.newest(src);
                d.there = SaveCompare.newest(dst);
            }
        }
        for (Map.Entry<String, File> u : UserSaveDirs.others(src).entrySet()) {
            File du = new File(dst.getPath() + SaveStore.USER_SUFFIX + u.getKey());
            if (!SaveStore.hasFiles(u.getValue())) continue;
            if (!SaveStore.hasFiles(du)) {
                try (SaveStore.Lock ld = SaveStore.lock(dst); SaveStore.Lock lu = SaveStore.lock(du)) { SavesFolder.copyPart(u.getValue(), du); }
                copied = true;
                continue;
            }
            if (SaveStore.pending(u.getValue()) || SaveStore.pending(du))
                throw new IOException("a restore of another user's save was not finished: start the game once, which finishes it, then try again");
            if (!SaveCompare.sameUser(u.getValue(), du)) {
                d.pairs.add(new File[] {u.getValue(), du});
                d.from = Math.max(d.from, SaveCompare.newestIn(u.getValue()));
                d.there = Math.max(d.there, SaveCompare.newestIn(du));
            }
        }
        if (!d.pairs.isEmpty()) r.differ.add(d);
        else if (copied) r.copied.add(label(e));
        else r.same.add(label(e));
    }

    private static AlertDialog.Builder summary(Activity a, String to, Result r) {
        StringBuilder s = new StringBuilder();
        if (r.stop != null) s.append(r.stop);
        else {
            boolean asks = !r.differ.isEmpty();   // the change waits for the last answer (changed): not "now" yet
            s.append(asks ? "Each game's save goes into " : "Each game's save is now in ").append(where(to)).append(to != null ? ", in a folder named after its title ID" : "")
                    .append(asks ? ", once you have chosen which save plays for the games below." : ".");
            if (!r.copied.isEmpty()) s.append("\n\nCopied: ").append(String.join(", ", r.copied)).append(". The old copies stay where they were: nothing was deleted.");
            if (!r.same.isEmpty()) s.append("\n\nAlready there, the same save: ").append(String.join(", ", r.same)).append('.');
            if (!r.differ.isEmpty()) {
                List<String> n = new ArrayList<>();
                for (Differ d : r.differ) n.add(d.label);
                s.append("\n\nA different save in each place: ").append(String.join(", ", n)).append(". You choose next which one plays.");
            }
            s.append("\n\nA game with its own save folder (its Folders) keeps that one.");
        }
        return new dev.peanuts.ui.Sheet(a).setTitle(r.stop != null ? "Saves folder not changed" : to != null ? "Saves folder set" : "Saves folder turned off").setMessage(s);
    }
}
