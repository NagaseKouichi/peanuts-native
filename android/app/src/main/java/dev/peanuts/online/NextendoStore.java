package dev.peanuts.online;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyStore;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * Where Nextendo's sign-ins live: one encrypted record a Peanuts user (files/nextendo/&lt;uid&gt;.acct, AES-GCM under a key in the Android Keystore that never
 * leaves it), with the refresh token, the game token and its end, the account's Nextendo name, the chosen flag and Nextendo's last refusal. Files, not
 * preferences: the game's process reads a record fresh at its start. A record that does not decrypt (the app's data restored on another phone, where the key is
 * not) reads as no record. Nothing here is ever logged. Also the device-wide values: Nextendo's rate limit (Retry-After) and the installed versions the
 * launcher last read (a plain preferences file both processes read).
 */
final class NextendoStore {
    private NextendoStore() {}

    static final String TAG = "peanuts-online";
    private static final String DIR = "nextendo", KEY = "peanuts_nextendo_accounts", VERSIONS = "peanuts_online_versions", WAIT = "wait_until";

    // ---- A user's record ----

    /** The user's record, or an empty one (no account) */
    static Map<String, Object> read(Context c, String uid) {
        File f = file(c, uid);
        if (f == null || !f.isFile()) return new LinkedHashMap<>();
        try {
            String s = new String(Files.readAllBytes(f.toPath()), StandardCharsets.US_ASCII).trim();
            String[] p = s.split(":");
            if (p.length != 3 || !p[0].equals("1")) return new LinkedHashMap<>();
            Cipher ci = Cipher.getInstance("AES/GCM/NoPadding");
            ci.init(Cipher.DECRYPT_MODE, key(), new GCMParameterSpec(128, Base64.decode(p[1], Base64.NO_WRAP)));
            Map<String, Object> rec = NextendoJson.object(new String(ci.doFinal(Base64.decode(p[2], Base64.NO_WRAP)), StandardCharsets.UTF_8));
            return rec == null ? new LinkedHashMap<>() : rec;
        } catch (Exception e) {
            Log.w(TAG, "an online account record does not read (" + e.getClass().getSimpleName() + "): as none");
            return new LinkedHashMap<>();
        }
    }

    /** Writes the user's record whole (a temporary file renamed over it); an empty record removes the file */
    static void write(Context c, String uid, Map<String, Object> rec) throws IOException {
        File f = file(c, uid);
        if (f == null) throw new IOException("not a Peanuts user");
        if (rec.isEmpty()) { if (f.exists() && !f.delete()) throw new IOException("cannot remove an account record"); return; }
        File dir = f.getParentFile(), tmp = new File(f.getPath() + ".tmp");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make the accounts folder");
        try {
            Cipher ci = Cipher.getInstance("AES/GCM/NoPadding");
            ci.init(Cipher.ENCRYPT_MODE, key());
            byte[] ct = ci.doFinal(NextendoJson.write(rec).getBytes(StandardCharsets.UTF_8));
            String out = "1:" + Base64.encodeToString(ci.getIV(), Base64.NO_WRAP) + ":" + Base64.encodeToString(ct, Base64.NO_WRAP);
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(out.getBytes(StandardCharsets.US_ASCII)); o.getFD().sync(); }
        } catch (IOException e) {
            throw e;
        } catch (Exception e) {
            throw new IOException("cannot encrypt the account record: " + e.getClass().getSimpleName());
        }
        if (!tmp.renameTo(f)) { if (!tmp.delete()) Log.w(TAG, "a temporary account file stays"); throw new IOException("cannot replace the account record"); }
    }

    /** The Peanuts users with a record here */
    static List<String> users(Context c) {
        List<String> out = new ArrayList<>();
        File[] all = new File(c.getApplicationContext().getFilesDir(), DIR).listFiles();
        if (all != null) for (File f : all) {
            String n = f.getName();
            if (n.endsWith(".acct") && Nextendo.user(n.substring(0, n.length() - 5))) out.add(n.substring(0, n.length() - 5));
        }
        return out;
    }

    /** The records as the account's rules read and write them (NextendoAccount) */
    static NextendoAccount.Records records(Context c) {
        Context app = c.getApplicationContext();
        return new NextendoAccount.Records() {
            @Override public Map<String, Object> read(String uid) { return NextendoStore.read(app, uid); }
            @Override public void write(String uid, Map<String, Object> rec) throws IOException { NextendoStore.write(app, uid, rec); }
            @Override public List<String> users() { return NextendoStore.users(app); }
            @Override public NextendoAccount.Records.Held refreshLock(String uid) throws IOException { return lock(app, uid); }
        };
    }

    /** The user's refresh lock (files/nextendo/&lt;uid&gt;.lock), across the app's processes: a refresh in one waits for a refresh in another */
    static NextendoAccount.Records.Held lock(Context c, String uid) throws IOException {
        File f = file(c, uid);
        if (f == null) throw new IOException("not a Peanuts user");
        File dir = f.getParentFile(), l = new File(dir, uid + ".lock");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make the accounts folder");
        java.io.RandomAccessFile raf = new java.io.RandomAccessFile(l, "rw");
        java.nio.channels.FileLock held;
        try { held = raf.getChannel().lock(); }
        catch (IOException | RuntimeException e) { raf.close(); throw e; }
        return () -> {
            try { held.release(); } catch (IOException e) { Log.w(TAG, "a refresh lock: " + e.getClass().getSimpleName()); }
            try { raf.close(); } catch (IOException e) { Log.w(TAG, "a refresh lock: " + e.getClass().getSimpleName()); }
        };
    }

    /** A signed-out user's lock file goes too (Nextendo.signOut): taken first, so a refresh another process has under way ends before */
    static void dropLock(Context c, String uid) throws IOException {
        File f = file(c, uid);
        if (f == null || !new File(f.getParentFile(), uid + ".lock").isFile()) return;
        NextendoAccount.Records.Held held = lock(c, uid);
        try { if (!new File(f.getParentFile(), uid + ".lock").delete()) Log.w(TAG, "a refresh lock file stays"); }
        finally { held.release(); }
    }

    /** Nextendo's Retry-After as the calls keep it (NextendoApi.Wait): the device-wide value below */
    static NextendoApi.Wait waits(Context c) {
        Context app = c.getApplicationContext();
        return new NextendoApi.Wait() {
            @Override public long until() { return waitUntil(app); }
            @Override public void until(long ms) { waitUntil(app, ms); }
        };
    }

    /** The record's file for a Peanuts user ID; null for anything else (Nextendo.user) */
    private static File file(Context c, String uid) {
        return Nextendo.user(uid) ? new File(new File(c.getApplicationContext().getFilesDir(), DIR), uid + ".acct") : null;
    }

    private static SecretKey key() throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
        ks.load(null);
        KeyStore.Entry e = ks.getEntry(KEY, null);
        if (e instanceof KeyStore.SecretKeyEntry) return ((KeyStore.SecretKeyEntry) e).getSecretKey();
        KeyGenerator g = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        g.init(new KeyGenParameterSpec.Builder(KEY, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).setKeySize(256).build());
        return g.generateKey();
    }

    // ---- Device-wide values ----

    private static SharedPreferences prefs(Context c) { return c.getApplicationContext().getSharedPreferences(VERSIONS, Context.MODE_MULTI_PROCESS); }

    /** Nextendo's Retry-After: nothing is asked of it before this time (ms since the epoch; 0 none) */
    static long waitUntil(Context c) { return prefs(c).getLong(WAIT, 0); }
    static void waitUntil(Context c, long until) { prefs(c).edit().putLong(WAIT, until).commit(); }

    /** The installed version of a game as the launcher last read it (its pack and profile), null when not read */
    static String installed(Context c, String titleId) { return titleId == null ? null : prefs(c).getString("v." + titleId.toUpperCase(java.util.Locale.ROOT), null); }
    static void installed(Context c, String titleId, String version) {
        if (titleId == null) return;
        String k = "v." + titleId.toUpperCase(java.util.Locale.ROOT);
        if (version == null) prefs(c).edit().remove(k).commit(); else if (!version.equals(installed(c, titleId))) prefs(c).edit().putString(k, version).commit();
    }

    /** A plain file of the accounts folder (the catalog), not encrypted: it holds nothing of an account */
    static File plain(Context c, String name) { return new File(new File(c.getApplicationContext().getFilesDir(), DIR), name); }
}
