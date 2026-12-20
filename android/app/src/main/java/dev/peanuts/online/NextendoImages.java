package dev.peanuts.online;

import java.net.URI;
import java.net.URISyntaxException;

/**
 * The pictures Nextendo's answers point at (an avatar, a game's icon): loaded only from nextendo.network itself over https, so no other host learns who
 * looks, at most {@link #MAX_BYTES}, and decoded only when the picture's own size is sane, scaled down to what a row shows ({@link #sample}). Plain Java
 * (the decode is BitmapFactory's on the phone).
 */
final class NextendoImages {
    private NextendoImages() {}

    static final int MAX_BYTES = 256 * 1024, MAX_SIDE = 2048, SHOW = 256;
    static final String HOST = "nextendo.network";

    /** The address of a picture Peanuts may load: https on nextendo.network, no user, no port, a path; null for anything else */
    static String address(String url) {
        if (url == null || url.length() > 512) return null;
        try {
            URI u = new URI(url);
            if (!"https".equals(u.getScheme()) || !HOST.equals(u.getHost()) || u.getRawUserInfo() != null || u.getPort() != -1) return null;
            String path = u.getRawPath();
            return path != null && path.startsWith("/") && u.getRawFragment() == null ? u.toASCIIString() : null;
        } catch (URISyntaxException e) {
            return null;
        }
    }

    /** The power of two that brings a w by h picture to at most show a side; 0: not one to decode (no size, or a side past MAX_SIDE) */
    static int sample(int w, int h, int show) {
        if (w <= 0 || h <= 0 || w > MAX_SIDE || h > MAX_SIDE || show <= 0) return 0;
        int s = 1;
        while (Math.max(w, h) / (s * 2) >= show) s *= 2;
        return s;
    }
}
