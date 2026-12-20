package dev.peanuts.folders;

import android.app.Activity;
import android.content.Context;

import dev.peanuts.PeanutsPrefs;
import dev.peanuts.launch.FrontendFolder;
import dev.peanuts.ui.PUi;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Every kind of folder, in the order Settings › Library lists them (issue #546: several of each). The picker's request codes are the ones these folders had
 * before (LibrarySettings: 61 the game folder, 62 the update folder, 68 a build folder), so a picker still open across an app update lands where it did.
 */
public final class FolderKinds {
    private FolderKinds() {}

    public static final FolderKind GAMES = new FolderKind("games", "Game folder", "Games", "folder-games",
            "NSP, NSZ, XCI, XCZ, .nup files and dump folders",
            "The app shows every game inside on Home.",
            "Pick a folder with your games", 61, 0, false,
            new FolderKind.Store() {
                @Override public List<String> read(android.content.Context c) { return PeanutsPrefs.gameDirs(c); }
                @Override public void write(android.content.Context c, List<String> dirs) { PeanutsPrefs.gameDirs(c, dirs); }
            }, null);

    public static final FolderKind ADDONS = new FolderKind("addons", "Update and DLC folder", "Updates and DLC", "addons",
            "Matched to their games by title ID",
            "Updates and DLC inside are matched to their games by title ID.",
            "Pick a folder with updates or DLC", 62, 0, false,
            new FolderKind.Store() {
                @Override public List<String> read(android.content.Context c) { return PeanutsPrefs.addonDirs(c); }
                @Override public void write(android.content.Context c, List<String> dirs) { PeanutsPrefs.addonDirs(c, dirs); }
            }, null);

    public static final FolderKind BUILDS = new FolderKind("builds", "Build folder", "Builds", "folder-build",
            "Where new builds go, one folder for each game",
            "New builds go to the default folder. A game page can pick another one.",
            "Pick a build folder", 68, 0, true,
            new FolderKind.Store() {
                @Override public List<String> read(android.content.Context c) { return PeanutsPrefs.buildDirs(c); }
                @Override public void write(android.content.Context c, List<String> dirs) { PeanutsPrefs.buildDirs(c, dirs); }
            }, null);

    /** The saves folder before the store's last write: what Pick another replaced (null: the app's storage), for the copy that follows (SAVES' added) */
    private static String savesBefore;

    /**
     * The Saves folder (issue #1270: PeanutsPrefs.saveDir, dev.nxnative.android.DefaultSaves): one folder, where each game's save goes in a folder named after
     * its title ID, so a sync app such as Syncthing can reach them. Setting it, picking another or turning it off copies every game's save across first (never
     * deleting, and never over a save unasked: two different saves are asked about); a game that runs, a copy that fails, or the old folder out of reach leaves
     * the setting as it was. A game with a save folder of its own (Folders) keeps that one.
     */
    public static final FolderKind SAVES = new FolderKind("saves", "Saves folder", "Saves", "folder-saves",
            "Where every game's save goes, for a sync app such as Syncthing",
            "Each game's save is in a folder named after its title ID here, its device save and other users' saves beside it. A game with its own save folder keeps that one.",
            "Pick the folder for your saves", 76, 1, false,
            new FolderKind.Store() {
                @Override public List<String> read(Context c) {
                    List<String> dirs = new ArrayList<>();
                    String d = PeanutsPrefs.saveDir(c);
                    if (d != null) dirs.add(d);
                    return dirs;
                }
                @Override public void write(Context c, List<String> dirs) {
                    savesBefore = PeanutsPrefs.saveDir(c);
                    PeanutsPrefs.saveDir(c, dirs.isEmpty() ? null : dirs.get(0));
                }
            },
            new FolderKind.Hooks() {
                @Override public void added(Activity a, String path, Runnable done) {
                    String before = savesBefore;
                    String why = dev.nxnative.android.DefaultSaves.refuse(path);
                    if (why != null) {
                        PeanutsPrefs.saveDir(a, before);
                        PUi.explain(a, "Not a saves folder", why, path).setPositiveButton("OK", null).setOnDismissListener(x -> done.run()).show();
                        return;
                    }
                    // LibraryFolders.picked stored the new folder before this hook: the old one is put back until the last answer, so a game started meanwhile
                    // plays where it did (DefaultSaves.changed); the new one is stored only once the saves are in place
                    PeanutsPrefs.saveDir(a, before);
                    dev.nxnative.android.DefaultSaves.changed(a, before, path, ok -> { PeanutsPrefs.saveDir(a, ok ? path : before); done.run(); });
                }
                @Override public void removing(Activity a, String path, Runnable remove) {
                    // out of reach: nothing can be copied back, so it stops, as a game's start does. The folder itself gone or no All files access (unreachable): a
                    // folder gone for good can still be turned off, after a warning that the app's older copies play then. Only one game's folder in it gone:
                    // that game's card fixes it (Fix the saves folder); turning off without a copy would leave every other game on its older copy
                    String gone = dev.nxnative.android.DefaultSaves.outOfReach(a, path);
                    if (gone != null) {
                        boolean folder = dev.nxnative.android.DefaultSaves.unreachable(a, path) != null;
                        android.app.AlertDialog.Builder b = PUi.explain(a, folder ? "Saves folder out of reach" : "A game's save folder is gone",
                                gone + (folder ? "" : " Its card on Home has \"Fix the saves folder\", which puts its save back first.") + " " + dev.nxnative.android.DefaultSaves.NOT_CHANGED, path)
                                .setPositiveButton("OK", null);
                        if (folder) b.setNeutralButton("Turn off anyway", (d, w) -> PUi.confirmDanger(a, "Turn off without copying?",
                                        "The saves in " + path + " cannot be read now, so none is copied back. Each game then plays its copy in the app's storage, which may be "
                                        + "older, or a new empty save. Nothing is deleted: once the folder is back, set it again, and each game with two different saves is asked about.",
                                        "Turn off anyway", () -> { dev.nxnative.android.DefaultSaves.forget(a, path); remove.run(); }));
                        b.show();
                        return;
                    }
                    PUi.confirmDanger(a, "Turn off the saves folder?", "Each game's save is copied back into the app's storage and plays from there. A game with a different "
                            + "save in each place asks which one to keep. The saves in " + path + " stay as they are: nothing is deleted.", "Turn off",
                            () -> dev.nxnative.android.DefaultSaves.changed(a, path, null, ok -> { if (ok) remove.run(); }));
                }
                @Override public CharSequence state(Context c, String path) {
                    int n = dev.nxnative.android.DefaultSaves.count(path);
                    return n == 0 ? "No saves in it yet" : n == 1 ? "Saves of 1 game" : "Saves of " + n + " games";
                }
                @Override public String removeLabel() { return "Turn off"; }
                @Override public CharSequence removeNote() { return "Turn off copies each game's save back into the app's storage, and asks about a game with two different saves. The saves in this folder stay."; }
                @Override public CharSequence sheetLine(Context c, String path) { return SAVES.about; }
                @Override public CharSequence accessNeed(String path) { return "The app needs All files access to keep the saves in " + path + ". Allow it, then pick the folder again."; }
            });

    /** A frontend's pictures (ES-DE, Cocoon: FrontendMedia): each game's cover and banner come from here, Game options › Pictures can still choose others */
    public static final FolderKind MEDIA = new FolderKind("media", "Frontend pictures", "Frontend pictures", "picture",
            "Covers and banners from ES-DE, Cocoon and the like",
            "Each game takes its cover and banner from the pictures your frontend scraped into this folder. The app copies them and changes nothing here.",
            "Pick your frontend's downloaded_media folder", 75, 0, false,
            new FolderKind.Store() {
                @Override public List<String> read(android.content.Context c) { return PeanutsPrefs.mediaDirs(c); }
                @Override public void write(android.content.Context c, List<String> dirs) { PeanutsPrefs.mediaDirs(c, dirs); }
            },
            new FolderKind.Hooks() {
                @Override public CharSequence state(android.content.Context c, String path) {
                    String l = FrontendMedia.layout(FrontendMedia.systemDir(new java.io.File(path)));
                    if (l != null) return l;
                    return android.os.Environment.isExternalStorageManager() ? "No ES-DE or Cocoon pictures for the Switch in it" : "Allow all files access to read it";
                }
            });

    /**
     * The Frontend folder (issue #475, FrontendFolder): one folder where the app keeps a small entry file per game that is ready to play, which frontends
     * such as Cocoon list and start. Its store is FrontendFolder.set, so the entries move with Pick another and leave with Turn off (later, when that cannot
     * be done now); the row's line is what the last run did, and it follows each run.
     */
    public static final FolderKind FRONTEND = new FolderKind("frontend", "Frontend folder", "Frontend", "external",
            "Each game ready to play gets a small file here that frontends such as Cocoon list and start.",
            "Each game ready to play has a small file here, named after the game. Frontends such as Cocoon list these files as games and start them in this app. The app keeps the files current and changes only the ones it wrote.",
            "Pick a folder your frontend lists games from", 74, 1, false,
            new FolderKind.Store() {
                @Override public List<String> read(Context c) {
                    String d = PeanutsPrefs.frontendDir(c);
                    List<String> dirs = new ArrayList<>();
                    if (d != null) dirs.add(d);
                    return dirs;
                }
                @Override public void write(Context c, List<String> dirs) { FrontendFolder.set(c, dirs.isEmpty() ? null : dirs.get(0), null); }
            },
            new FolderKind.Hooks() {
                @Override public void removing(Activity a, String path, Runnable remove) {
                    PUi.confirmDanger(a, "Turn off the frontend folder?", "The app removes the files it wrote in " + path + ", so frontends no longer list these games after their next rescan. Your games, builds and saves stay.",
                            "Turn off", remove);
                }
                @Override public CharSequence state(Context c, String path) { return FrontendFolder.state(c); }
                @Override public String removeLabel() { return "Turn off"; }
                @Override public CharSequence removeNote() { return "Turn off takes the files the app wrote out of this folder. Your games, builds and saves stay."; }
                @Override public CharSequence sheetLine(Context c, String path) { return FRONTEND.about; }   // not what the library found in it
                @Override public void rows(Activity a, Runnable refresh) { FrontendFolder.onRun(refresh); }
                @Override public void resumed(Activity a) { FrontendFolder.resumed(a); }
                @Override public CharSequence accessNeed(String path) { return "The app needs All files access to write the games' files into " + path + ". Allow it, then come back."; }
            });

    public static final List<FolderKind> ALL = Collections.unmodifiableList(Arrays.asList(GAMES, ADDONS, BUILDS, SAVES, MEDIA, FRONTEND));

    /** The kind of this key, else null */
    public static FolderKind of(String key) {
        for (FolderKind k : ALL) if (k.key.equals(key)) return k;
        return null;
    }

    /** The kind whose picker this request code is, else null */
    public static FolderKind ofRequest(int request) {
        for (FolderKind k : ALL) if (k.request == request) return k;
        return null;
    }
}
