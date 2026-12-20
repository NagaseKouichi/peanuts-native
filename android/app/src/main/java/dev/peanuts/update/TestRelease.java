package dev.peanuts.update;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Map;

import dev.nxnative.android.BuildConfig;

/**
 * A release in a folder in place of GitHub, for trying the update on a device without one (peanuts-docs/development/UPDATES.md, Trying it): test builds only, never the
 * release. update.txt's {@code dir=<folder>} holds {@code releases.json} (the releases API's JSON) and the APKs by the last part of their browser_download_url;
 * {@code kbs=<speed>}, {@code cut=<bytes>} (each answer breaks there), {@code offline=1} and {@code metered=1} make the network what it should be.
 */
public final class TestRelease implements ApkDownload.Web {
    static volatile TestRelease on;
    private final Map<String, String> o;
    private final File dir;

    private TestRelease(Map<String, String> o) { this.o = o; this.dir = new File(o.get("dir")); }

    /** The folder's list when update.txt (o) names one, null otherwise and always in the release */
    public static String list(Map<String, String> o) throws IOException {
        on = BuildConfig.NX_RELEASE || !o.containsKey("dir") ? null : new TestRelease(o);
        if (on == null) return null;
        if (o.containsKey("offline")) throw new UnknownHostException("offline=1");
        return new String(Files.readAllBytes(new File(on.dir, "releases.json").toPath()), StandardCharsets.UTF_8);
    }

    static boolean metered() { return on != null && on.o.containsKey("metered"); }

    private long number(String key) { try { return Long.parseLong(o.getOrDefault(key, "0")); } catch (NumberFormatException e) { return 0; } }

    @Override public ApkDownload.Answer get(String url, long from, String etag) throws IOException {
        if (o.containsKey("offline")) throw new UnknownHostException("offline=1");
        File f = new File(dir, new File(url).getName());
        if (!f.isFile()) return answer(404, null, new ByteArrayInputStream(new byte[0]));
        FileInputStream in = new FileInputStream(f);
        in.skip(from);
        long kbs = number("kbs"), cut = number("cut");
        return answer(from > 0 ? 206 : 200, "bytes " + from + "-" + (f.length() - 1) + "/" + f.length(), new InputStream() {
            private long n;
            @Override public int read() throws IOException { byte[] b = new byte[1]; return read(b, 0, 1) < 0 ? -1 : b[0] & 255; }
            @Override public int read(byte[] b, int off, int len) throws IOException {
                if (cut > 0 && n >= cut) throw new java.net.SocketException("cut=" + cut);
                int k = in.read(b, off, cut > 0 ? (int) Math.min(len, cut - n) : len);
                if (k > 0) n += k;
                if (kbs > 0 && k > 0) try { Thread.sleep(Math.max(1, k / 1024 * 1000 / kbs)); } catch (InterruptedException e) { throw new IOException(e); }
                return k;
            }
            @Override public void close() throws IOException { in.close(); }
        });
    }

    private static ApkDownload.Answer answer(int code, String range, InputStream body) {
        return new ApkDownload.Answer() {
            @Override public int code() { return code; }
            @Override public String header(String name) { return "Content-Range".equals(name) ? range : null; }
            @Override public InputStream body() { return body; }
            @Override public void close() throws IOException { body.close(); }
        };
    }
}
