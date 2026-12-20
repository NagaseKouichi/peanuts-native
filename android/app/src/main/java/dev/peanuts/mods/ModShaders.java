package dev.peanuts.mods;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The shaders a files mod brings (peanuts-docs/development/android/SHADERS.md "Shaders a mod brings"). A mod with models of its own brings shaders the game's library does not have, and
 * the host left their draws out. Each mod with files gets a library of those shaders, made by {@link #TOOL} in the packer (PackService MSG_MOD_SHADERS) into
 * &lt;mod&gt;/shaders/v-&lt;DMSH_VK_CHAIN&gt;/, or the answer "none" there when its files hold no new one; it goes with the mod. A start passes the libraries of the mods
 * it takes files from as {@link #ENV} (vka_shader.c searches them after the game's). Plain Java, so it is tested on the JVM alone (peanuts/tests/test_mod_shaders_java.py)
 */
public final class ModShaders {
    private ModShaders() {}

    public static final String ENV = "DM_VK_SHLIB_MODS", TOOL = "dm/peanuts/mods/mod_shaders.py", LIB = "dmsh_vk.lib", NONE = "none", FAILED_MARK = "failed";
    /** The packer's answers (PackService MSG_MOD_SHADERS_DONE): every mod done, a tool that failed, the packer busy with a build or another tool, stopped by the player */
    public static final int DONE = 0, FAILED = 1, BUSY = -2, STOPPED = 130;
    public static final String KEY_TITLE = "title", KEY_PACK = "pack", KEY_MODS = "mods", KEY_CODE = "code", KEY_LINE = "line";

    /** A mod's folder for one library version: &lt;mod&gt;/shaders/v-&lt;chain&gt; */
    public static File dir(File modDir, String chain) { return new File(new File(modDir, "shaders"), "v-" + chain); }

    /** The mod's library of this version (it may not exist) */
    public static File lib(File modDir, String chain) { return new File(dir(modDir, chain), LIB); }

    /** Whether the tool has answered for the mod's files at this version: its library, or "none" (nothing new in them) */
    public static boolean done(File modDir, String chain) { return lib(modDir, chain).isFile() || new File(dir(modDir, chain), NONE).isFile(); }

    /** The mods of a start (ModRuntime.forStart) whose files the tool has not looked at for this version, first mod first */
    public static List<ModStore.Mod> todo(List<ModStore.Mod> mods, String chain) {
        List<ModStore.Mod> out = new ArrayList<>();
        for (ModStore.Mod m : mods) if (m.enabled && m.hasRomfs() && !done(m.dir, chain) && !new File(dir(m.dir, chain), FAILED_MARK).isFile()) out.add(m);   // a mod the tool failed on is not asked again at this version
        return out;
    }

    /** The {@link #ENV} line for the mods of a start (ModRuntime.forStart): their libraries, first mod first; null when none has one */
    public static String envLine(List<ModStore.Mod> mods, String chain) {
        StringBuilder b = new StringBuilder();
        for (ModStore.Mod m : mods) {
            File l = lib(m.dir, chain);
            if (m.enabled && m.hasRomfs() && l.isFile()) b.append(b.length() > 0 ? ":" : "").append(l.getPath());
        }
        return b.length() == 0 ? null : ENV + "=" + b;
    }

    /** The log of a title's mod shaders in the app's own files (the packer writes it, the launcher reads its progress) */
    public static File logFile(File filesDir, String titleId) { return new File(filesDir, "mod_shaders/" + titleId.toUpperCase(Locale.ROOT) + ".log"); }

    /** The line the packer writes before each mod's run: its name follows */
    public static final String MOD_LINE = "== mod: ";
    private static final Pattern LINE = Pattern.compile("(?m)^(?:== mod: (.+)|progress: (\\d+)/(\\d+)|progress (\\d+) (\\d+)\\b.*)$");

    /**
     * The wait's text from the log: the mod in hand, then what the tool does with it and how far ("Track Pack: finding its shaders, 40 %.", "Track Pack:
     * translating its new shaders, 1,170 of them, 37 %."); before the first line, "Getting ready."
     */
    public static String progressText(String log) {
        String mod = null; long done = -1, total = 0; boolean build = false;
        Matcher m = LINE.matcher(log == null ? "" : log);
        while (m.find()) {
            if (m.group(1) != null) { mod = m.group(1).trim(); done = -1; build = false; }
            else if (m.group(2) != null) { done = Long.parseLong(m.group(2)); total = Long.parseLong(m.group(3)); build = false; }
            else { done = Long.parseLong(m.group(4)); total = Long.parseLong(m.group(5)); build = true; }
        }
        if (mod == null) return "Getting ready.";
        if (done < 0 || total <= 0) return mod + ": finding its shaders.";
        int pct = (int) Math.min(100, done * 100 / total);
        return build ? String.format(Locale.ROOT, "%s: translating its new shaders, %,d of them, %d %%.", mod, total, pct)
                : String.format(Locale.ROOT, "%s: finding its shaders, %d %%.", mod, pct);
    }

    /** The line under it (play: Play started it, so the game follows) */
    public static String waitText(boolean play) {
        String t = "Once for each mod: its new models draw only with them. This takes a minute or two for a large mod.";
        return play ? t + " Then the game starts." : t;
    }
}
