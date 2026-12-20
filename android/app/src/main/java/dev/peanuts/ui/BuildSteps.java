package dev.peanuts.ui;

import android.content.Context;

import dev.peanuts.build.BuildHistory;
import dev.peanuts.build.BuildListener;
import dev.peanuts.build.BuildPipeline;
import dev.peanuts.build.BuildQueue;
import dev.peanuts.build.BuildRequest;
import dev.peanuts.build.BuildTime;
import dev.peanuts.build.ModBuildPipeline;

import java.util.Map;

/**
 * A build as the Builds page and a game's Build area show it while it runs: its steps in words, the one it is in and how far, its percent and the time left
 * (BuildTime, from the builds this device ran before), and why a stopped build stopped, in words. The numbers come from BuildPipeline (a game's own build) or
 * ModBuildPipeline (a build with mods, which has no steps of its own here).
 */
final class BuildSteps {
    private BuildSteps() {}

    /** The steps in the order a build runs them (BuildHistory's constants) */
    static final String[] NAMES = {"Importing the game", "Converting the game's code", "Finding the shaders", "Making shaders for this phone", "Finishing up",
            "Installing the companion"};

    /** What runs now */
    static final class Now {
        String titleId = "", name = "";
        int id, percent, stage = -1, stagePercent = -1;
        long left = -1;
        long[] times = new long[BuildHistory.STEPS];
        String detail = "";
        boolean mods, importing, companion;
        BuildTime.Estimate estimate;
    }

    /** The build that runs now (a game's own, else one with mods), null when none runs */
    static Now now(Context c) {
        int id = BuildPipeline.running();
        if (id != 0) {
            Map<String, Object> s = BuildPipeline.snapshot();
            Now n = new Now();
            n.id = id;
            if (s != null) {
                n.titleId = String.valueOf(s.get("title_id"));
                n.name = String.valueOf(s.get("name"));
                Object p = s.get("percent");
                n.percent = p instanceof Integer ? (Integer) p : 0;
                n.detail = String.valueOf(s.get("detail"));
            }
            BuildQueue.Item it = BuildPipeline.queue(c).get(id);
            BuildRequest r = it == null ? null : it.request;
            if (it != null && n.name.isEmpty()) n.name = it.name();
            n.importing = r != null && r.needsImport();
            n.companion = r != null && r.companionPackage != null;
            n.estimate = estimate(c, n.titleId, r == null || !r.needsImport() ? 0 : BuildPipeline.importBytes(r), n.companion);
            n.stage = BuildPipeline.stage();
            n.times = BuildPipeline.stageTimes();
            double f = BuildPipeline.stageFraction();
            if (n.stage >= 0 && f < 0 && n.estimate.ms[n.stage] > 0) f = Math.min(0.95, Math.max(0, n.times[n.stage]) / (double) n.estimate.ms[n.stage]);   // a step without a count: by its time
            n.stagePercent = f < 0 ? -1 : (int) Math.round(f * 100);
            long planned = BuildPipeline.leftMs();   // as the bar plans it (BuildPercent), else from the history's estimate
            n.left = planned >= 0 ? planned : n.stage < 0 ? n.estimate.total : BuildTime.left(n.estimate, n.stage, Math.max(0, f));
            return n;
        }
        if (ModBuildPipeline.running() != 0) {
            Now n = new Now();
            n.id = ModBuildPipeline.running();
            n.mods = true;
            n.titleId = ModBuildPipeline.runningTitle();
            n.name = ModBuildPipeline.runningName();
            n.percent = ModBuildPipeline.percent();
            n.detail = ModBuildPipeline.detail();
            return n;
        }
        return null;
    }

    /** How long a build of this game takes here: the import's bytes (0: none), its profile's shader count, the companion after it */
    static BuildTime.Estimate estimate(Context c, String titleId, long importBytes, boolean companion) {
        BuildTime.Plan p = new BuildTime.Plan();
        p.importBytes = importBytes;
        p.shaders = Upstream.shaderTotal(titleId);
        p.companion = companion;
        BuildHistory h = BuildPipeline.history(c);
        return BuildTime.of(h == null ? null : h.list(), p);
    }

    /** "3 min", "Less than a minute" for a step's time; "" when it was not timed */
    static String took(long ms) {
        if (ms < 0) return "";
        if (ms < 60_000) return "Less than a minute";
        return Math.round(ms / 60_000.0) + " min";
    }

    /** Whether the build runs this step (an import only for a game file that needs one, the companion only when one is installed after it) */
    static boolean runs(Now n, int step) {
        if (step == BuildHistory.IMPORT) return n.importing || n.stage == BuildHistory.IMPORT;
        if (step == BuildHistory.COMPANION) return n.companion || n.stage == BuildHistory.COMPANION;
        return true;
    }

    /** Why a build stopped, in a sentence a player reads first (its message's first line keeps the details) */
    static String cause(String code, String message) {
        String first = message == null ? "" : message.split("\n")[0].trim();
        if (code == null) code = "";
        switch (code) {
            case BuildListener.CANCELLED: return first.startsWith("Paused") ? first : "Stopped by you. What it made so far is kept.";
            case BuildListener.OUT_OF_SPACE: return first.isEmpty() ? "Not enough space. What it made so far is kept." : first;
            case BuildListener.ADDON_MISSING: return first.isEmpty() ? "Its shaders need DLC that was not imported." : first;
            case BuildListener.FILE_MISSING: return first.isEmpty() ? "A game file is no longer where it was found." : first;
            case BuildListener.WRONG_VERSION: return first.isEmpty() ? "This game version is untested." : first;
            default: return first.isEmpty() ? "The build stopped." : first;
        }
    }

    /** The short cause beside a stopped build's name in a list */
    static String shortCause(String code) {
        if (code == null) code = "";
        switch (code) {
            case BuildListener.CANCELLED: return "Stopped by you";
            case BuildListener.OUT_OF_SPACE: return "Stopped: not enough space";
            case BuildListener.ADDON_MISSING: return "Stopped: its shaders need the DLC";
            case BuildListener.FILE_MISSING: return "Stopped: a game file is gone";
            case BuildListener.FILE_DAMAGED: return "Stopped: a game file is damaged";
            case BuildListener.WRONG_VERSION: return "Stopped: untested game version";
            case BuildListener.INVALID_DUMP: return "Stopped: the game files cannot be used";
            case BuildListener.VERSION_UNPLAYABLE: return "Stopped: it needs another game version";   // PEANUTS: a guest Vulkan game's other version (#2184)
            case BuildListener.STALLED: return "Stopped: it made no progress";
            default: return "Stopped";
        }
    }
}
