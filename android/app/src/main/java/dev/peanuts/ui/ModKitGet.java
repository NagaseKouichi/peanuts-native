package dev.peanuts.ui;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;

import java.io.IOException;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.function.Consumer;

import dev.peanuts.build.BuildLogBundle;
import dev.peanuts.build.Kits;
import dev.peanuts.build.KitsAhead;
import dev.peanuts.build.ModKits;
import dev.peanuts.mods.ModPort;

/**
 * The mod kit of a mod that is being added or converted (peanuts-docs/development/BUILD-KITS.md, "Mod kits"): the newest one this app can run, from the releases when the player
 * allowed downloads, else from this device. Called by the worker that installs the mod, which waits here for the player's answer when there is something to ask:
 * whether to download (a kit is 64 KB), or what to do when that failed. Nothing is fetched before the yes.
 */
public final class ModKitGet {
    private ModKitGet() {}

    /** No kit, and why, in player words: nothing was installed or changed */
    public static final class NoKit extends IOException { NoKit(String why) { super(why); } }

    private enum Answer { ALLOW, HERE, FILE, AGAIN, CANCEL }

    private static boolean offered;   // in this run of the app, the player kept to the kit that is here: not asked again at the next mod

    /** Off the UI thread. say: what goes on, for the row or the dialog that shows the install */
    public static ModPort port(Activity a, ModKits.Mod mod, Consumer<String> say) throws NoKit {
        Context app = a.getApplicationContext();
        Kits.Log log = s -> android.util.Log.i("peanuts", s);
        boolean picked = false;   // the player gave a kit file: that is the kit then
        while (true) {
            String failed = null;
            boolean may = ModKits.fetches() && Kits.allowed(app);
            if (may) {
                say.accept("Getting the mod kit…");
                ModKits.refresh(app, log);
                ModKits.Kit k = ModKits.newest(app, mod.titleId, mod.port, false);
                if (k != null && !ModKits.here(app, k)) {
                    try { ModKits.download(app, k); } catch (IOException e) { failed = e.getMessage() == null ? "no internet" : e.getMessage(); log.line("mod kit " + k + ": " + failed); }
                }
            }
            ModKits.Kit newest = ModKits.newest(app, mod.titleId, mod.port, false);
            if (newest == null) throw new NoKit("The mod kit of " + mod.name + " needs a newer Peanuts Native. Nothing was changed.");
            ModPort here = ModKits.here(app, mod.titleId, mod.port, log);
            boolean ask = here == null || !may && ModKits.fetches() && !offered && !picked;
            if (!ask) { say.accept("Mod kit " + here.version + "."); return here; }
            switch (ask(a, mod, newest, here, may, failed)) {
                case ALLOW: Kits.allow(app, true); KitsAhead.schedule(app); break;
                case HERE: offered = true; break;
                case FILE: file(a); picked = true; break;
                case AGAIN: break;
                default: throw new NoKit(mod.name + " was made for another version of the game, and its mod kit converts it. Without the kit nothing was changed.");
            }
        }
    }

    /** The question, on the UI thread, and the player's answer; a page that goes away under it is a Cancel */
    private static Answer ask(Activity a, ModKits.Mod mod, ModKits.Kit k, ModPort here, boolean may, String failed) {
        BlockingQueue<Answer> answer = new ArrayBlockingQueue<>(1);
        a.runOnUiThread(() -> {
            if (a.isFinishing() || a.isDestroyed()) { answer.offer(Answer.CANCEL); return; }
            Sheet.Body box = new Sheet.Body(a);
            String size = BuildLogBundle.size(k.size);
            box.text(here != null ? mod.name + " installs with its mod kit. Version " + here.version + " is on this device. Allow downloads to install with the newest one."
                    : !ModKits.fetches() ? mod.name + " was made for another version of the game. Its mod kit converts it, and this app does not download kits. Pick the kit's file."
                    : !may ? mod.name + " was made for another version of the game. Its mod kit converts it for yours and is downloaded once, " + size + "."
                    : "Version " + k.version + " of " + mod.name + "'s mod kit could not be downloaded" + (failed == null ? "." : " (" + failed + ")."));
            box.note("Kits come from Peanuts Native's releases on GitHub, and Settings turns downloads off again. The mod itself is never downloaded.");
            AlertDialog.Builder d = PUi.sheet(a, here != null ? mod.name + "'s mod kit" : may ? "Mod kit not downloaded" : mod.name + " needs its mod kit", box);
            if (ModKits.fetches()) d.setPositiveButton(may ? "Try again" : "Allow downloads", Feel.confirm((x, w) -> answer.offer(may ? Answer.AGAIN : Answer.ALLOW)));
            if (here != null) d.setNegativeButton("Use " + here.version, (x, w) -> answer.offer(Answer.HERE));
            else {
                d.setNeutralButton("Use a kit file…", (x, w) -> answer.offer(Answer.FILE));
                d.setNegativeButton("Cancel", (x, w) -> answer.offer(Answer.CANCEL));
            }
            d.setOnDismissListener(x -> answer.offer(here != null ? Answer.HERE : Answer.CANCEL));   // after a button's own answer, which is the first
            d.show();
        });
        try { return answer.take(); } catch (InterruptedException e) { Thread.currentThread().interrupt(); return Answer.CANCEL; }
    }

    /** Use a kit file…, and its end: the loop above looks whether the kit is here now */
    private static void file(Activity a) {
        BlockingQueue<Boolean> end = new ArrayBlockingQueue<>(1);
        a.runOnUiThread(() -> KitImportUi.pick(a, null, () -> end.offer(true)));
        try { end.take(); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
    }
}
