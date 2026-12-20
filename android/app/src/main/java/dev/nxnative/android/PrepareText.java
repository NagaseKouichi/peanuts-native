package dev.nxnative.android;

import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The words of Prepare (the on-device job's card and Home's game cards) for the player: what happened and what to do, in one or two short sentences, with the
 * technical part (file paths, a tool's last [RED] line, exit codes, build IDs) kept apart for the card's Details, which the player can open and copy. Also what a
 * failure offers: Retry when running the step again can help, Try anyway when the job can go on with a check relaxed (with an honest warning), nothing when this app
 * version does not include the game, and an update when this app build itself is broken (its files do not match each other). No Android classes: LauncherJvmTest
 * runs it on the Mac.
 */
public final class PrepareText {   // PEANUTS: Home and Prepare use the same failure summary
    private PrepareText() {}

    /**
     * What a failed job's card offers: run the step again, go on with the check relaxed (Job "try_anyway"), nothing (this app cannot do it), or another app build
     * (this build is broken: no Retry; the release app offers Check for updates)
     */
    static final String FIX_RETRY = "retry", FIX_ANYWAY = "anyway", FIX_NONE = "none", FIX_UPDATE = "update";

    /**
     * The start of vk_android_build.py check_translator's refusal after "[RED] ": the APK's translator library is not the one its own tools expect (a library from
     * another source tree, an embedded source that is not the lock's, a library without --tree-sha). Nothing on the phone can mend it; Gradle's nxPackXlateCheck
     * stops such a build (android/ONDEVICE.md, In the APK). test_android_preparetext.py checks the tool still prints this text
     */
    static final String XLATE_MISMATCH = "translator does not match the lock file: ";

    /** The card's text for an APK whose translator does not match its tools (XLATE_MISMATCH) */
    static final String XLATE_MISMATCH_TEXT = "This app version's shader maker does not match the rest of the app, so Retry will not help. Install the latest release "   // PEANUTS: build text in the player's words (0.1.8)
            + "of the app, or share the build log with a bug report.";

    /**
     * The stable ids of the build's errors (the build side of the error catalogue, dm/tools/errors.tsv, whose rows are the game's ends): job.json keeps the id
     * as error_id, Details and the build log zip's summary.txt start with it, so a report names its error without the player's words
     */
    static final String ID_PROFILE_KEY = "build-profile-key", ID_TOOL_BUG = "build-tool-bug", ID_READ = "build-read-error", ID_EXCEPTION = "build-tool-error",
            ID_XLATE = "build-xlate-mismatch", ID_DAMAGED = "build-file-damaged", ID_MEMORY = "build-memory", ID_SPACE = "build-storage-full",
            ID_SHADERS_FAILED = "build-shaders-failed", ID_SHADERS_ABSENT = "build-shaders-absent", ID_KILLED = "build-killed", ID_STOPPED = "build-tool-stopped",
            ID_APP = "build-app-error", ID_KILLED_AGAIN = "build-killed-repeatedly", ID_GUEST_VULKAN = "build-guest-vulkan-version";   // PEANUTS: ID_GUEST_VULKAN (#2184)

    /** A profile (dm/games/<title ID>/game.tsv) without a key a tool needs: games/game.py's KeyError, an app bug for that game that Retry cannot mend */
    static final Pattern PROFILE_KEY = Pattern.compile("KeyError: '[^']*game\\.tsv has no key (\\w+)'");
    /**
     * Python exceptions that come from the tool's own logic: the same input stops the same way at every Retry. Not ValueError or IndexError: the tools raise them for
     * damaged or cut game data (shader_split.py reads them as "not readable", ttdat.py's damaged chunk, frostbite.py), which a new dump mends; not ImportError: a
     * library that fails to load under memory pressure loads at the next try
     */
    static final Pattern BUG_EXCEPTION = Pattern.compile("^(KeyError|TypeError|AttributeError|AssertionError|NameError|UnboundLocalError|ZeroDivisionError"
            + "|NotImplementedError|RecursionError|SyntaxError|LookupError)\\b");
    /** Python exceptions of reading or writing a file: the files or the storage, which Retry (or a new dump) can mend */
    static final Pattern READ_EXCEPTION = Pattern.compile("^(OSError|IOError|EOFError|FileNotFoundError|PermissionError|IsADirectoryError|UnicodeDecodeError|BlockingIOError)\\b");   // the runner names an exception by type(e).__name__: zlib.error and struct.error are a bare "error", left to the generic Retry
    /** The app's own folder for the packer's copy of the repository: shortened in the technical line to the repository's own path */
    private static final Pattern REPO_COPY = Pattern.compile("/data/(?:data|user/\\d+)/[\\w.]+/files/pack/[0-9a-f]+/repo/");

    /** The technical line Details starts with: the id, the step, the exit code and the tool's reason, the app's copy of the repository shortened */
    static String tech(String id, String step, int code, String red) {
        return id + ": " + step + ", code " + code + (red.isEmpty() ? "" : ", " + REPO_COPY.matcher(red).replaceAll(""));
    }

    private static Failure coded(String id, String step, int code, String red, Failure f) {
        Failure c = new Failure(f.text, tech(id, step, code, red) + "\n" + f.detail, f.fix, f.cause, f.lacks, f.of);
        c.id = id;
        return c;
    }

    /** What a failure the app cannot name asks of the player: the card keeps the tool's own words for Details and the build log */
    static final String RETRY_SHARE = "Tap Retry. If it stops again, share the build log with a bug report.";

    /** A failure: text for the card (short, plain), detail for Details (may be long), fix: FIX_* */
    static final class Failure {
        final String text, detail, fix;
        // PEANUTS begin: why, for a failure whose cause the player can mend (CAUSE_*; "" for the others), with its counts: Job.fail keeps them in job.json, where
        // the build reads them (dev.peanuts.build.AutoRelax: such a job is not tried anyway for the player) and the pack's note gets them (dev.peanuts.build.PackNote)
        final String cause;
        final long lacks, of;
        /** The error's stable id (ID_*, "build-..."; job.json's error_id, the first word of Details), or "" for a failure that has none yet */
        String id = "";

        Failure(String text, String detail, String fix, String cause, long lacks, long of) {
            this.text = text; this.detail = detail == null ? "" : detail; this.fix = fix; this.cause = cause; this.lacks = lacks; this.of = of;
        }

        Failure(String text, String detail, String fix) { this(text, detail, fix, "", 0, 0); }
        // PEANUTS end
    }

    /** PEANUTS: a failure's cause (Failure.cause): shaders that come from files the import does not have, in an import without add-on content (addonNotImported) */
    static final String CAUSE_ADDON = "addon_not_imported";
    /** PEANUTS: a failure's cause: a game file whose index points outside it (shader_split.py damaged(), GitHub issue #561); dev.peanuts.build.Prepare ends the build as FILE_DAMAGED on it */
    public static final String CAUSE_DAMAGED = "game_file_damaged";
    /** PEANUTS: a failure's cause: a guest Vulkan game packed from a version it cannot play from (GUEST_VULKAN_ONLY, #2184); dev.peanuts.build.Prepare ends the build as VERSION_UNPLAYABLE on it */
    public static final String CAUSE_GUEST_VULKAN = "guest_vulkan_version";
    /**
     * PEANUTS: what pack_android.py's [RED] line says (its GUEST_VULKAN_ONLY) when a guest Vulkan game (guest_vulkan row: Hades) is packed from another main build than
     * the row's, before the version it plays from and a ';'. test_android_preparetext.py checks the tool still prints this text
     */
    static final String GUEST_VULKAN_ONLY = "draws with its own Vulkan shaders, which this app passes to the phone only for";
    /** PEANUTS: what shader_split.py's [RED] line for such a file says after the file's path */
    static final String DAMAGED = ": the game file is damaged: ";

    /** The warning Try anyway shows before it relaxes a check: what may go wrong, plainly */
    static final String ANYWAY_WARNING = "This goes on without the check that stopped it. The game may not start, may crash, or may draw parts wrongly or not at all. "
            + "It has not been tested this way. Your game files and saves are not changed.";

    static String lower(String s) { return s.isEmpty() ? s : s.substring(0, 1).toLowerCase(Locale.ROOT) + s.substring(1); }

    static String capital(String s) { return s.isEmpty() ? s : s.substring(0, 1).toUpperCase(Locale.ROOT) + s.substring(1); }

    /**
     * A tool step (step: Job.STEP_TEXT's words) that ended with a non-zero exit code; lastRed: its log's last [RED] line (or null), log: the step's log file. The
     * kinds the tools report most (memory, storage, shaders that did not translate, a dump whose shaders are not the profile's) get a sentence of their own
     */
    static Failure toolStopped(String step, int code, String lastRed, String log) {
        String red = lastRed == null ? "" : lastRed.replaceFirst("^\\[RED\\]\\s*", "").trim();
        String detail = step + " ended with code " + code + "." + (red.isEmpty() ? "" : "\nLast error: " + red) + (log == null ? "" : "\nLog: " + log);   // PEANUTS: build text in the player's words (0.1.8)
        String what = step + " stopped.";
        if (red.startsWith(XLATE_MISMATCH))
            return coded(ID_XLATE, step, code, red, new Failure(what + " " + XLATE_MISMATCH_TEXT, detail, FIX_UPDATE));
        // PEANUTS begin: a damaged game file stops the step the same way at every try: no Retry (FIX_NONE), and the build offers the game's sheet (CAUSE_DAMAGED)
        if (red.contains(DAMAGED))
            return coded(ID_DAMAGED, step, code, red, new Failure(what + " A game file is damaged: " + shown(red.substring(0, red.indexOf(DAMAGED)))
                    + ". Copy or dump the game again, then import it again.", detail, FIX_NONE, CAUSE_DAMAGED, 0, 0));
        // PEANUTS end
        // PEANUTS begin: a guest Vulkan game's other version (#2184) stops the same way at every try: no Retry (FIX_NONE), the card names the version it plays from,
        // and the build offers the game's sheet, where that update is added (CAUSE_GUEST_VULKAN)
        int only = red.indexOf(GUEST_VULKAN_ONLY);
        if (only >= 0) {
            String rest = red.substring(only + GUEST_VULKAN_ONLY.length()).trim(), version = rest.contains(";") ? rest.substring(0, rest.indexOf(';')).trim() : "";
            return coded(ID_GUEST_VULKAN, step, code, red, new Failure(what + " This game plays only from " + (version.isEmpty() ? "" : version + ", ")
                    + "the version its own Vulkan shaders were checked with. Add that update to the game, then build again.", detail, FIX_NONE, CAUSE_GUEST_VULKAN, 0, 0));
        }
        // PEANUTS end
        if (red.contains("MemoryError") || red.contains("out of memory") || code == 137)
            return coded(ID_MEMORY, step, code, red, new Failure(what + " The phone ran out of memory. Close other apps, then tap Retry.", detail, FIX_RETRY));
        if (red.contains("No space left") || red.contains("ENOSPC"))
            return coded(ID_SPACE, step, code, red, new Failure(what + " The storage is full. Free some space, then tap Retry.", detail, FIX_RETRY));
        if (red.contains("did not build: no library written"))
            return coded(ID_SHADERS_FAILED, step, code, red, new Failure(what + " Some shaders could not be made. Try anyway builds the game without them, so some effects may not show.", detail, FIX_ANYWAY));   // PEANUTS: build text in the player's words (0.1.8)
        if (red.contains("are not in the package"))
            return coded(ID_SHADERS_ABSENT, step, code, red, new Failure(what + " The game files do not have the shaders this app expects for this game version. If you dumped the game again, tap Retry.", detail, FIX_RETRY));
        if (red.contains("Killed") || red.contains("ended with exit code -9") || code == -9)
            return coded(ID_KILLED, step, code, red, new Failure(what + " Android closed it. Close other apps, then tap Retry.", detail, FIX_RETRY));
        // An uncaught Python exception: a profile without a key and the tool's own logic stop the same way at every Retry (the Hades build of 0.1.10 was tried
        // nine times), so they offer none (FIX_UPDATE: another app version may mend it); a file that could not be read may read at the next try
        Matcher key = PROFILE_KEY.matcher(red);
        if (key.find())
            return coded(ID_PROFILE_KEY, step, code, red, new Failure(step + " stopped: this app version's setup for this game lacks its '" + key.group(1) + "' entry, so Retry "
                    + "will stop the same way. Check Settings › Updates for a newer version, or share the build log with a bug report.", detail, FIX_UPDATE));
        Matcher bug = BUG_EXCEPTION.matcher(red);
        if (bug.find())
            return coded(ID_TOOL_BUG, step, code, red, new Failure(step + " stopped on a bug in the app's tools (" + bug.group(1) + "), so Retry will stop the same way. "
                    + "Check Settings › Updates for a newer version, or share the build log with a bug report.", detail, FIX_UPDATE));
        Matcher io = READ_EXCEPTION.matcher(red);
        if (io.find())
            return coded(ID_READ, step, code, red, new Failure(step + " stopped: a file could not be read or written (" + io.group(1) + "). " + RETRY_SHARE, detail, FIX_RETRY));
        if (StopReason.EXCEPTION.matcher(red).matches() || red.contains("Traceback") || red.contains(".py:"))
            return coded(ID_EXCEPTION, step, code, red, new Failure(step + " stopped on an unexpected error. " + RETRY_SHARE, detail, FIX_RETRY));
        return coded(ID_STOPPED, step, code, red, new Failure(what + " " + RETRY_SHARE, detail, FIX_RETRY));
    }

    /**
     * A step's log read for the reason of a stop: the last [RED] line, or a Python traceback's last line ("KeyError: 'x'") when it comes later. The packer's runner
     * (android/ondevice/dm_pack.c) writes an uncaught exception as a [RED] line of its own; the traceback is read too, so a tool run without it (or whose [RED] line
     * could not be written) still gives its card a reason. Lines as PackService's Tail hands them over: trimmed, one at a time
     */
    static final class StopReason {
        static final Pattern EXCEPTION = Pattern.compile("^(?:[A-Za-z_][A-Za-z0-9_]*\\.)*[A-Za-z_][A-Za-z0-9_]*(?:Error|Exception|Exit|Interrupt)(?::\\s.*)?$");   // PEANUTS: build text in the player's words (0.1.8)
        private boolean inTrace;
        volatile String reason;   // read by the step once its Tail thread is done

        /** line: one trimmed log line; true when it is a [RED] line */
        boolean line(String line) {
            if (line.startsWith("[RED] ")) { reason = line; inTrace = false; return true; }
            if (line.startsWith("Traceback (most recent call last):")) inTrace = true;
            else if (inTrace && EXCEPTION.matcher(line).matches()) { reason = line; inTrace = false; }   // frames and code lines before it never match: "File …", "raise …"
            return false;
        }
    }

    /** The job itself failed (an exception in the service): plain words, the exception in Details */
    static Failure crashed(String step, String exception) {
        Failure f = new Failure(step + " stopped because of a problem in the app. " + RETRY_SHARE, ID_APP + ": " + step + ", " + exception, FIX_RETRY);
        f.id = ID_APP;
        return f;
    }

    /** PEANUTS: repeated service restarts can follow a crash, memory pressure, or an unreported exit. */
    static Failure killed(String step, int times) {
        Failure f = new Failure("Android closed the build " + times + " times while " + lower(step) + ". Close other apps, then tap Retry.",
                ID_KILLED_AGAIN + ": " + step + ", ended by Android " + times + " times\n"
                + "If Android reported low memory, close other apps before retrying. If it stops again, share the build log with a bug report.", FIX_RETRY);
        f.id = ID_KILLED_AGAIN;
        return f;
    }

    /** The split's shaders differ from the profile's list: a dump of another version, modified or incomplete; Try anyway builds what the profile's list finds in it */
    static Failure shadersDiffer(String name, String version, String detail) {
        return new Failure("The shaders in your game files are not the ones this app knows for " + forGame(name, version) + ", so the game files may be incomplete or "
                + "changed. Dump the game again and tap Retry, or tap Try anyway.", detail, FIX_ANYWAY);
    }

    // PEANUTS begin: a split that lacks some of the profile's shaders says how many and names one, and tells add-on content (DLC) that was not imported from a dump
    // of another version (2026-11-15). PackService.splitMatchesProfile gathers the evidence. No game is known that needs the add-on words: the case they were
    // written for (Mario Kart 8 Deluxe, 135 of 29,785) was the shaders of another version in the profile's shader_versions, which is no failure at all now
    // (ShaderLibs.otherVersionKeys, checked first). They are said only when nothing else is known to explain the missing shaders (ShaderLibs.addonCase, the rule of
    // scripts/pack_android.py lacking_shaders), as one possible reason and no more, and are untested against a real game
    private static String count(long n) { return String.format(Locale.getDefault(), "%,d", n); }

    /** The game for a main text: its name, then the version in the player's words when there is one ("Some Game, version 1.2.0"; Profile.shownVersion) */
    private static String forGame(String name, String version) { return name + (version == null || version.isEmpty() ? "" : ", " + version); }

    /** A RomFS path for the card's main text, which carries no slash: "/Course/Gu_Cloud/course.ptcl" → "Course › Gu_Cloud › course.ptcl" */
    static String shown(String romfsPath) { return romfsPath.replaceFirst("^/+", "").replace("/", " › "); }

    /**
     * absent of the profile's total shaders are missing, every one of them from a file (file: one of them, a RomFS path) that the import does not have, and the
     * import has no add-on content. nup: the game is a .nup file (the app's own import, or the PC builder's), which has to be made again with the DLC (the game
     * sheet's Import again); else a dump folder. No profile says whether its game has add-on content, so it is named as one possible reason, not as a fact. The
     * failure carries its cause and counts (CAUSE_ADDON): the build stops with this card and lets the player choose, where it presses Try anyway by itself for
     * the other failures
     */
    static Failure addonNotImported(String name, long absent, long total, String file, boolean nup, String detail) {
        return new Failure(count(absent) + " of the " + count(total) + " shaders this app knows for " + name + " are missing, all of them from files that are not in your "
                + "game files, for example " + shown(file) + ". One possible reason is DLC that was not part of the " + (nup ? "import" : "dump") + ": if you have DLC for "
                + "this game, " + (nup ? "set the DLC folder in Settings under Library, then tap Import again on the game page"
                : "dump the game again with its DLC and tap Retry") + ". Try anyway builds without them, so what those files hold may be drawn without "
                + "its materials.", detail, FIX_ANYWAY, CAUSE_ADDON, absent, total);
    }

    /** shadersDiffer with what is missing: missing of the profile's total shaders, example: a RomFS path of one, or its key */
    static Failure shadersDiffer(String name, String version, long missing, long total, String example, String detail) {
        return new Failure(count(missing) + " of the " + count(total) + " shaders this app knows for " + forGame(name, version) + (version == null || version.isEmpty() ? "" : ",") + " are not in your game files"
                + (example.startsWith("/") ? ", for example one from " + shown(example) : "") + ". The game files may be incomplete or changed. Dump the game again and "
                + "tap Retry, or tap Try anyway.", detail, FIX_ANYWAY);
    }

    /** shadersDiffer when the dump could not be asked what it lacks: the same words, and the add-on content named as a possible reason */
    static Failure shadersDifferUnread(String name, String version, String detail) {
        return new Failure(shadersDiffer(name, version, detail).text + " If you have DLC for this game, it may be missing from the game files.", detail, FIX_ANYWAY);
    }

    /** The split read no shader at all, of a game whose profile does not say it has none (ShaderLibs.noNvnShaders): no pack is made, since it could not draw */
    static Failure noShadersRead(String name, String detail) {
        return new Failure("The app found no shaders in the game files of " + name + ", so the game could not draw and was not built. Dump the game again, then tap "
                + "Retry. If it stops again, share the build log with a bug report.", detail, FIX_RETRY);
    }
    // PEANUTS end

    /** A job for a game this app version does not include (Profile.missing): nothing to retry */
    static Failure notIncluded(String sentence) { return new Failure(sentence, "", FIX_NONE); }

    /**
     * The card's main text for a failed job. A job of this version keeps its short text in "error" (structured) and the rest in "error_detail"; an older job kept
     * everything in "error": then the card says only where it stopped, and the old text goes to Details (failedDetail)
     */
    static String failedText(String step, String error, boolean structured) {
        if (structured && !error.isEmpty()) return error;
        return "The build stopped while " + lower(step) + ". Tap Retry. Details says why.";
    }

    // PEANUTS begin: the failed card's main line (both build cards): what stopped and what to do, in the player's words. The tool's own last line (an exception,
    // an exit code, a file name) stays in Details and the build log, where a bug report takes it from: on the card it read as the app's words (2026-11-24)
    public static String failureSummary(String step, String error, String detail) {
        String summary = error.split("\n", 2)[0].trim();
        return summary.isEmpty() ? step + " stopped. " + RETRY_SHARE : summary;
    }
    // PEANUTS end

    static String failedDetail(String error, String detail, boolean structured) { return structured ? detail : error; }

    /**
     * The line under the progress bar: "37 %", then the shaders when the job knows how many there are ("21,548 shaders left" during the step, "1,234 of 22,852
     * shaders" otherwise), the time left and the unchanged ones a shader update keeps. Never "0 of 0": without a total the shaders are left out
     */
    static String progressLine(long percent, boolean during, long done, long total, String eta, long kept) {
        StringBuilder s = new StringBuilder(String.format(Locale.getDefault(), "%d %%", percent));
        if (total > 0) {
            if (during) s.append(String.format(Locale.getDefault(), ", %,d shaders left", Math.max(0, total - done)));   // PEANUTS: build text in the player's words (0.1.8)
            else if (done > 0) s.append(String.format(Locale.getDefault(), ", %,d of %,d shaders", done, total));
            else s.append(String.format(Locale.getDefault(), ", %,d shaders to make", total));
        } else if (kept > 0) {
            s.append(", shaders are up to date");
        }
        if (during && eta != null && !eta.isEmpty()) s.append(", ").append(eta);
        if (kept > 0 && total > 0) s.append(String.format(Locale.getDefault(), ", %,d kept from before", kept));
        return s.toString();
    }

    /**
     * A step and what its tool says it is doing now (a "stage: <text>" line), with a count when there is one: "Finding the shaders: reading the game's program",
     * "Rewriting the game's code: rewriting main (1 of 3)". The tools write the text in lower case after the colon
     */
    static String withNote(String step, String note, String count) {
        return step + (note == null || note.isEmpty() ? "" : ": " + note) + (count == null || count.isEmpty() ? "" : ", " + count);   // PEANUTS: build text in the player's words (0.1.8)
    }

    /**
     * " · still working, last update 3 min ago" after a minute or more without a line from the running step's tool, else "": a phase that prints nothing for long
     * (a large file read, a storage flush) shows that the app has not stopped watching it, and how long it has been
     */
    static String quietText(long seconds) {
        if (seconds < 60) return "";
        long m = seconds / 60;
        return m < 60 ? ", still working (no news for " + m + " min)"   // PEANUTS: build text in the player's words (0.1.8)
                : String.format(Locale.getDefault(), ", still working (no news for %d h %02d min)", m / 60, m % 60);
    }

    /**
     * The shaders step while a delta update writes out the shaders it keeps from the older library (vk_android_build.py's "keep" stage, before it translates the
     * others): "Keeping the shaders already translated: 12,000 of 42,800"
     */
    static String keepText(long done, long total) {
        return "Keeping the shaders made before" + (total > 0 ? String.format(Locale.getDefault(), ": %,d of %,d", Math.min(done, total), total) : "");   // PEANUTS: build text in the player's words (0.1.8)
    }

    /**
     * A step and its count from the tool's progress lines (Job.stepText; not the shaders step's, which counts shaders). The split counts the dump's files it
     * reads, not shaders (shader_split.py's "progress: <files done>/<files>"), so its count says so: "Finding the shaders: 1,203 of 1,890 files". part: the
     * tool's "<n>%" inside a large file, added as ", 40 % of a large file" (PEANUTS: build text in the player's words (0.1.8))
     */
    /** A step's count alone, for after its stage text (withNote): "203 of 1,442 files", "40 % of a large file"; "" while it has none */
    static String countText(boolean files, long done, long total, String part) {
        String c = total > 0 ? String.format(Locale.getDefault(), files ? "%,d of %,d " + (total == 1 ? "file" : "files") : "%,d of %,d", done, total) : "";   // PEANUTS: build text in the player's words (0.1.8)
        String p = part != null && part.matches("\\d+%") ? part.replace("%", " %") + " of a large file" : "";
        return c.isEmpty() ? p : p.isEmpty() ? c : c + ", " + p;
    }

    static String stepCountText(String step, boolean files, long done, long total, String part) {
        String count = files ? (total > 0 ? String.format(Locale.getDefault(), ": %,d of %,d %s", done, total, total == 1 ? "file" : "files") : "")
                : total > 1 ? String.format(Locale.getDefault(), ": %,d of %,d", done, total) : total == 1 || done == 0 ? "" : String.format(Locale.getDefault(), ": %,d", done);   // PEANUTS: build text in the player's words (0.1.8)
        return step + count + (part != null && part.matches("\\d+%") ? (count.isEmpty() ? ": " : ", ") + part.replace("%", " %") + " of a large file" : "");
    }

    /**
     * Why a game card needs preparing, in a few words for the card (the full reason goes to its Details): no pack yet, a pack that cannot be read, a pack whose code
     * was left unfinished, or a Prepare that stopped part way (a job beside the dump that is not done)
     */
    static String needsPreparing(boolean packThere, boolean unfinished, boolean jobStopped) {
        if (jobStopped) return "The build was not finished. Tap Continue preparing to go on from where it stopped.";   // PEANUTS: build text in the player's words (0.1.8)
        if (unfinished) return "The game's build was left unfinished. Tap Prepare to finish it. It takes a few minutes, and the shaders are kept.";
        if (packThere) return "The game's build cannot be read. Tap Prepare to build it again.";
        return "Not built yet. Tap Prepare to build it from your game files.";
    }

    /** vk_android_build.py open_packs under Try anyway (DMSH_VK_REQUIRE_ALL=0): "[RED] <n> of the <m> shaders to build are not in the package …" */
    private static final Pattern MISSING = Pattern.compile("^\\[RED\\] (\\d+) of the (\\d+) shaders to build are not in the package .*library is written without them");

    /** {n, m} from the shaders step's line naming the shaders this game version lacks (Try anyway), else null */
    static long[] missingShaders(String line) {
        Matcher m = MISSING.matcher(line);
        return m.find() ? new long[] {Long.parseLong(m.group(1)), Long.parseLong(m.group(2))} : null;
    }

    /** One sentence for the player after a Try anyway whose game version lacks some of the profile's shaders; supported: Profile.supportedShort */
    static String missingShadersText(long n, long of, String supported) {
        return String.format(Locale.US, "%,d of its %,d shaders are not in this game version, so some things may not draw. All of them are in %s.", n, of, supported);
    }
}
