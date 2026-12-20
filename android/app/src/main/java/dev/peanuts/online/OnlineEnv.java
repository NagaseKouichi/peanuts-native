package dev.peanuts.online;

/**
 * PEANUTS: the environment keys that turn online play on or carry the Nextendo account (dm/peanuts/net/README.md). Only the launcher writes them, from its own
 * sign-in and the player's choice for this start (Play together, peanuts-docs/multiplayer/PLAY-TOGETHER.md, contracts 1 and 3). A line that names one in env.txt,
 * env-&lt;id&gt;.txt, Settings › Advanced, a game's own lines or a pack's is refused (GameActivity.guard), so no file a game or a pack brings can start networking or
 * stand in for the account. Plain Java, for the JVM test.
 */
public final class OnlineEnv {
    private OnlineEnv() {}

    /** The keys a start's online lines carry (Nextendo.envLines, through PlayMode): the switch, the account and its country */
    public static final String ONLINE = "PN_ONLINE", PID = "PN_NEXTENDO_PID", TOKEN = "PN_NEXTENDO_TOKEN", COUNTRY = "PN_NEXTENDO_COUNTRY";

    /** PN_ONLINE, PN_ONLINE_UNVERIFIED and every PN_NEXTENDO_* key (the account, the redirect's addresses, the extra pins, the country) */
    public static boolean launcherOnly(String key) {
        return key.startsWith("PN_ONLINE") || key.startsWith("PN_NEXTENDO_");
    }
}
