package dev.peanuts.ui;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

import java.io.IOException;
import java.io.InputStream;

import dev.peanuts.build.Kits;

/**
 * Use a kit file… (peanuts-docs/development/BUILD-KITS.md): the system's file picker for a build kit's or a mod kit's .zip, for a phone without internet. The file is taken only when a
 * manifest the app trusts names its SHA-256 (Kits.importFile), off the UI thread. The pick comes back through MainActivity.onActivityResult →
 * LibrarySettings.result → {@link #result}.
 */
public final class KitImportUi {
    private KitImportUi() {}

    static final int REQ_KIT = 91;
    private static Runnable after;   // what a kit that was taken goes on with (the build card's: build the game)
    private static Runnable ended;   // the end of the pick, taken or not (an install that waits for it: ModKitGet)

    public static void pick(Activity a, Runnable afterTaken) { pick(a, afterTaken, null); }

    static void pick(Activity a, Runnable afterTaken, Runnable atEnd) {
        ended = atEnd;
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/x-zip-compressed", "application/octet-stream"});
        try { after = afterTaken; a.startActivityForResult(i, REQ_KIT); }
        catch (android.content.ActivityNotFoundException e) { after = null; Toasts.makeText(a, "This device has no file picker.", Toast.LENGTH_LONG).show(); end(); }
    }

    private static void end() { Runnable r = ended; ended = null; if (r != null) r.run(); }

    /** LibrarySettings.result: true when the request was this picker's */
    static boolean result(Activity a, int request, int result, Intent data) {
        if (request != REQ_KIT) return false;
        Runnable then = after;
        after = null;
        if (result != Activity.RESULT_OK || data == null || data.getData() == null) { end(); return true; }
        Uri u = data.getData();
        new Thread(() -> {
            String error = null;
            Kits.Taken taken = null;
            try (InputStream in = a.getContentResolver().openInputStream(u)) {
                if (in == null) throw new IOException("This file could not be opened.");
                taken = Kits.importFile(a, in);
            } catch (IOException | SecurityException e) {
                error = e.getMessage() == null ? "This file could not be read." : e.getMessage();
            } catch (RuntimeException e) {   // a provider's or a broken file's own failure: said, never the end of the app
                error = "This file could not be read.";
            }
            String why = error, file = displayName(a, u);
            boolean checked = taken != null && taken.checked;
            Kits.Taken got = taken;
            dev.peanuts.build.ModKits.Kit mod = taken == null ? null : taken.mod;
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) { end(); return; }
                if (why != null) { Feel.refused(a); new Sheet(a).setTitle("Kit file not used").setMessage(why).setPositiveButton("OK", null).setOnDismissListener(d -> end()).show(); return; }
                if (got != null && got.ask != null) { ask(a, got.ask, file, then); return; }   // an unsigned kit: the player's yes first, then (end) the rest
                if (got != null && mod == null) Library.kitsChanged();   // an unsigned kit used, or a checked one that ended it: the cover's mark at once
                if (mod != null) Toasts.makeText(a, "Mod kit " + mod.version + " checked. The game's Mods & Cheats offers it for the mod.", Toast.LENGTH_LONG).show();
                else if (got != null && got.unsigned) Toasts.makeText(a, "Unsigned build kit used. You said yes to this file before.", Toast.LENGTH_LONG).show();
                else if (checked) Toasts.makeText(a, "Build kit checked. Builds of this game use it.", Toast.LENGTH_LONG).show();
                else new Sheet(a).setTitle("Not checked")
                        .setMessage("No release names this build kit, so the app could not check where it comes from. It holds no code and only changes the game's "
                                + "tables, so builds of the game use it, and their card and log say so. Settings › App › Build kits stops using it.")
                        .setPositiveButton("OK", null).show();
                if (then != null) then.run();
                end();
            });
        }, "kit-import").start();
        return true;
    }

    /**
     * Allow unsigned build kits is on and no release names this kit file: the question, naming the file, kit.tsv's version and source, and the game. Yes is
     * remembered for this exact file (its SHA-256, Kits.acceptUnsigned), never for every kit; No drops the file and changes nothing
     */
    private static void ask(Activity a, Kits.Unsigned u, String file, Runnable then) {
        String game = u.adds ? u.name : Upstream.profiles().getOrDefault(u.titleId, u.name);
        StringBuilder m = new StringBuilder();
        m.append("File: ").append(file == null ? "a kit file" : file).append('\n');
        if (!u.version.isEmpty()) m.append("Version: ").append(u.version).append('\n');
        if (!u.source.isEmpty()) m.append("Source: ").append(u.source).append('\n');
        m.append("Game: ").append(game).append(" (").append(u.titleId).append(")\n");
        m.append("SHA-256: ").append(u.sha256, 0, 12).append("…\n\n");
        m.append(u.adds ? "This app version does not include this game. The kit adds it, listed from the next start of the app. "
                : "Builds of this game use this kit instead of the signed one, and may change how it plays. ");
        m.append(KitsUi.UNSIGNED_WARNING);
        android.content.Context app = a.getApplicationContext();
        new Sheet(a).setTitle("Use an unsigned build kit?").setMessage(m)
                .setPositiveButton("Use this kit", (d, w) -> new Thread(() -> {
                    String err = null;
                    try { Kits.acceptUnsigned(app, u.sha256); } catch (IOException e) { err = e.getMessage(); }
                    String said = err;
                    a.runOnUiThread(() -> {
                        if (a.isFinishing() || a.isDestroyed()) { end(); return; }
                        if (said != null) { Feel.refused(a); new Sheet(a).setTitle("Kit file not used").setMessage(said).setPositiveButton("OK", null).setOnDismissListener(x -> end()).show(); return; }
                        Library.kitsChanged();   // the game's cover says Unsigned kit at once
                        Toasts.makeText(a, u.adds ? "Unsigned build kit used. Close and open the app to see " + game + "." : "Unsigned build kit used. Builds of " + game + " use it.", Toast.LENGTH_LONG).show();
                        if (then != null) then.run();
                        end();
                    });
                }, "kit-yes").start())
                .setNegativeButton("Cancel", (d, w) -> { Kits.declineUnsigned(app, u.sha256); end(); })
                .setOnCancelListener(d -> { Kits.declineUnsigned(app, u.sha256); end(); })
                .show();
    }

    /** The picked file's name as the picker shows it, null when the provider gives none */
    private static String displayName(Activity a, Uri u) {
        try (android.database.Cursor c = a.getContentResolver().query(u, new String[] {android.provider.OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            return c != null && c.moveToFirst() ? c.getString(0) : null;
        } catch (RuntimeException e) { return null; }
    }
}
