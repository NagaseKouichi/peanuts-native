package dev.nxnative.android;

import android.content.Context;

import java.io.File;

/**
 * The app's own data root: getExternalFilesDir(null) (/storage/emulated/0/Android/data/&lt;package&gt;/files; the app's private folder when shared storage is not
 * there), as Eden keeps its user folder. Each app (test, play, release) has its own. It holds:
 * <ul>
 * <li>{@code saves/<title ID>} (and its device save {@code saves/<title ID>_device}): a game's save when no save folder was picked in Folders (Folders.save,
 *     GameActivity.saveDir; an older version's save beside the game is copied in once: SaveMigrate)</li>
 * <li>{@code packs/<title ID>/}: the pack Prepare makes (pack.tsv, the modules, shaders/v-&lt;V&gt;/), and the one Import pack… puts in (PackZip); Folders.packFor
 *     looks here after a picked pack folder and before the older places beside the game (Pack.find), which keep working</li>
 * </ul>
 * The host gets these as plain paths (DM_SAVE, the pack folder), as before. Android removes the folder with the app; the manifest's hasFragileUserData lets the user
 * keep it on uninstall. Save backups stay on shared storage (&lt;Switch2&gt;/save-backups/&lt;id&gt;: Prefs.backupsDir), so they outlive an uninstall either way.
 */
// PEANUTS: class and pack() made public (was package-private) so dev.peanuts.build.ModdedBuild/Prepare can ask for a modded variant's own pack
// folder by its variant id, the same call every other pack lookup already goes through (AppStorage.pack(c, titleId) - here titleId is a variant id
// like "<TITLEID>-mod-<hash>", ModStore.variantId, which this method treats as an ordinary title id: it only ever builds a path and recovers a swap).
public final class AppStorage {
    private AppStorage() {}

    static File root(Context c) {
        File f = c.getExternalFilesDir(null);
        return f != null ? f : c.getFilesDir();
    }

    /** A game's save in app storage, whatever Settings › Library › Saves folder says */
    static File appSave(Context c, String titleId) { return new File(root(c), "saves/" + titleId); }

    /**
     * A game's default save (no folder picked for it in Folders): {@code <saves folder>/<TITLE ID>} when Settings › Library › Saves folder is set (PEANUTS,
     * PeanutsPrefs.saveDir), else the app's saves/&lt;id&gt;. The app's save keeps playing while it holds a save and the saves folder's holds none, unless the
     * game lives in the saves folder (SavesFolder.pick): setting the folder never hides a save, and DefaultSaves copies the saves across when it is set.
     * While the saves folder is out of reach (no All files access, the folder gone) it is still the saves folder's, never the app's older copy: the Saves tab,
     * Back up saves and Restore saves see what the game plays, and a start refuses (saveFolderProblem)
     */
    static File save(Context c, String titleId) {
        File app = appSave(c, titleId), def = defaultSaveDir(c, titleId);
        if (def == null) return app;
        String root = dev.peanuts.PeanutsPrefs.saveDir(c);
        if (DefaultSaves.unreachable(c, root) != null) return def;
        return SavesFolder.pick(app, def, DefaultSaves.lives(c, titleId, root));
    }

    /**
     * Why a game's default save cannot be used now, null when it can (or no saves folder is set): the saves folder is out of reach (the app lost All files
     * access, an SD card that is out, a folder renamed or moved), or the game lives in it and its folder there is gone. A game's start refuses with it
     * (GameActivity.saveDir), and the launcher's card says it before Play (MainActivity.problem), as for a game's own save folder that is gone, so no game
     * starts on an older or an empty save while its own is somewhere else
     */
    static String saveFolderProblem(Context c, String titleId) {
        String root = dev.peanuts.PeanutsPrefs.saveDir(c);
        String why = DefaultSaves.unreachable(c, root);
        return why != null ? why : DefaultSaves.gameGone(c, root, titleId);
    }

    /** A game's folder in Settings › Library › Saves folder (PEANUTS, issue #1270): {@code <saves folder>/<TITLE ID>}, null when none is set */
    static File defaultSaveDir(Context c, String titleId) {
        String root = dev.peanuts.PeanutsPrefs.saveDir(c);
        if (root == null || root.isEmpty() || !dev.peanuts.PeanutsPrefs.validTitleId(titleId)) return null;
        return SavesFolder.folderIn(new File(root), titleId);
    }

    /** The folder that holds the packs (packs/&lt;title ID&gt;) */
    static File packs(Context c) { return new File(root(c), "packs"); }

    /** A game's pack folder: in app storage when it is there already, else the build folder's {@code <title ID>/pack} when the user set one (Settings ›
     *  Library › Build folder) — a new build then lands there instead of the app's own storage, organized by title ID; an existing pack already in app
     *  storage keeps using it, so setting the folder later never moves anything. A swap that stopped part way (PackZip.swapIn) is put back first. */
    public static File pack(Context c, String titleId) {
        File p = new File(packs(c), titleId);
        if (!new File(p, "pack.tsv").isFile()) {   // PEANUTS: no pack in app storage yet; a build folder, if set, is where a NEW one goes (PeanutsPrefs.buildPackDir)
            File build = dev.peanuts.PeanutsPrefs.buildPackDir(c, titleId);
            if (build != null) p = build;
        }
        PackZip.recover(p);
        return p;
    }
}
