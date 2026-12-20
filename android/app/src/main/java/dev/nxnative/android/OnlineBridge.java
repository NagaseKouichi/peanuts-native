package dev.nxnative.android;

/** PEANUTS: online play's way into the running host from dev.peanuts.online (Native is package-private here) */
public final class OnlineBridge {
    private OnlineBridge() {}

    /** A Nextendo game token renewed during the run, for the host's next sign-in (Native.nextendoToken); nothing without a loaded host. Never logged */
    public static void nextendoToken(String token) {
        if (token == null) return;
        try { Native.nextendoToken(token); } catch (UnsatisfiedLinkError e) { /* no host in this process */ }
    }
}
