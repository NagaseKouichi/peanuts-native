package dev.peanuts.online;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.UnsupportedEncodingException;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.util.Base64;
import java.util.HashMap;
import java.util.Map;
import java.util.function.Function;

/**
 * One sign-in's loopback, plain Java (NextendoAccountJvmTest drives it as a browser would): OAuth 2.0 with PKCE (S256) and a state, Nextendo's page in the
 * browser, the answer on a port of 127.0.0.1 this opens for it (Nextendo accepts any port of the registered http://127.0.0.1/callback). Only a /callback
 * with this sign-in's state ends it: an answer with another state (an old tab, another app on the phone) gets the browser's "didn't finish" page and the
 * wait goes on, so nothing on the phone can end or steer the sign-in. The wait ends on the code (the port closes at once), the player's own Cancel, or its
 * time; Peanuts coming to the front is no Back (a notification, the other screen or an intent bring it up while the player still signs in), so it ends
 * nothing.
 */
final class NextendoSignIn implements AutoCloseable {
    static final String CALLBACK = "/callback";
    /** How the wait ended without a code */
    static final String CANCELLED = "cancelled", TIMEOUT = "timeout", DENIED = "denied", MISMATCH = "mismatch";

    final String verifier, challenge, state, redirect;
    private final ServerSocket server;
    private volatile boolean cancelled;
    private volatile Socket client;   // the connection being read now: Cancel closes it too
    /** One connection's whole request line, however slowly it comes */
    static final int REQUEST_MS = 10_000;

    /** The browser's answer: the code, or why there is none (one of the words above) */
    static final class Result {
        final String code, why;
        Result(String code, String why) { this.code = code; this.why = why; }
    }

    NextendoSignIn(SecureRandom rnd) throws IOException {
        verifier = b64(bytes(rnd, 48));
        state = b64(bytes(rnd, 18));
        try { challenge = b64(MessageDigest.getInstance("SHA-256").digest(verifier.getBytes(StandardCharsets.US_ASCII))); }
        catch (NoSuchAlgorithmException e) { throw new IOException("no SHA-256"); }
        server = new ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"));
        redirect = "http://127.0.0.1:" + server.getLocalPort() + CALLBACK;
    }

    /** Nextendo's sign-in page for this sign-in */
    String page(String base, String clientId, String scopes) {
        return base + "/api/oauth/authorize?" + NextendoAccount.form("response_type", "code", "client_id", clientId, "redirect_uri", redirect, "scope", scopes,
                "state", state, "code_challenge", challenge, "code_challenge_method", "S256");
    }

    /** Ends a wait at once (the player's own Cancel): await answers CANCELLED */
    void cancel() {
        cancelled = true;
        try { server.close(); } catch (IOException e) { /* closed */ }
        Socket c = client;
        if (c != null) try { c.close(); } catch (IOException e) { /* closed */ }
    }

    @Override public void close() { try { server.close(); } catch (IOException e) { /* closed */ } }

    /**
     * Waits up to waitMs for this sign-in's answer. page: the browser's page at the end (true: the code came). Every other request gets a 404 (a favicon)
     */
    Result await(long waitMs, Function<Boolean, String> page) throws IOException {
        long end = System.currentTimeMillis() + waitMs;
        boolean mismatch = false;
        try {
            while (true) {
                long left = end - System.currentTimeMillis();
                if (left <= 0) return new Result(null, mismatch ? MISMATCH : TIMEOUT);
                server.setSoTimeout((int) Math.min(Integer.MAX_VALUE, left));
                Socket s;
                try { s = server.accept(); }
                catch (SocketTimeoutException e) { return new Result(null, mismatch ? MISMATCH : TIMEOUT); }
                catch (SocketException e) { if (cancelled) return new Result(null, CANCELLED); throw e; }
                try (Socket c = s) {
                    client = c;
                    if (cancelled) return new Result(null, CANCELLED);
                    Map<String, String> q = request(c);
                    boolean back = q != null;
                    boolean ours = back && q.get("state") != null && MessageDigest.isEqual(state.getBytes(StandardCharsets.US_ASCII), q.get("state").getBytes(StandardCharsets.US_ASCII));
                    String code = ours ? q.get("code") : null;
                    boolean ok = code != null && code.matches("[A-Za-z0-9._~\\-]{1,512}") && q.get("error") == null;
                    reply(c, back, back ? page.apply(ok) : "");
                    if (!back) continue;
                    if (!ours) { mismatch = true; continue; }
                    if (q.get("error") != null) return new Result(null, DENIED);
                    if (!ok) { mismatch = true; continue; }
                    return new Result(code, null);
                } catch (SocketTimeoutException e) {
                    // a connection that sent nothing in time: the wait goes on
                } catch (SocketException e) {
                    if (cancelled) return new Result(null, CANCELLED);   // Cancel closed the connection being read
                    // the other side went away: the wait goes on
                } finally {
                    client = null;
                }
            }
        } finally {
            close();
        }
    }

    /** The /callback request's query, empty when it does not read (a name given twice); null for anything else: another path or method, a line past 8 KiB */
    private static Map<String, String> request(Socket s) throws IOException {
        long end = System.currentTimeMillis() + REQUEST_MS;
        InputStream in = s.getInputStream();
        ByteArrayOutputStream line = new ByteArrayOutputStream();
        while (true) {
            long left = end - System.currentTimeMillis();
            if (left <= 0) throw new SocketTimeoutException("the request line took too long");
            s.setSoTimeout((int) left);
            int b = in.read();
            if (b < 0 || b == '\n') break;
            if (line.size() >= 8192) return null;
            line.write(b);
        }
        String[] req = new String(line.toByteArray(), StandardCharsets.US_ASCII).trim().split(" ");
        if (req.length != 3 || !"GET".equals(req[0]) || !req[1].startsWith(CALLBACK)) return null;
        String target = req[1];
        int qm = target.indexOf('?');
        if (!(qm < 0 ? target : target.substring(0, qm)).equals(CALLBACK)) return null;
        Map<String, String> q = new HashMap<>();
        if (qm < 0) return q;
        for (String kv : target.substring(qm + 1).split("&")) {
            int eq = kv.indexOf('=');
            String k = dec(eq < 0 ? kv : kv.substring(0, eq)), v = dec(eq < 0 ? "" : kv.substring(eq + 1));
            if (k == null || v == null || q.put(k, v) != null) return new HashMap<>();
        }
        return q;
    }

    private static String dec(String s) {
        try { return URLDecoder.decode(s, "UTF-8"); } catch (UnsupportedEncodingException | IllegalArgumentException e) { return null; }
    }

    private static void reply(Socket s, boolean back, String html) throws IOException {
        byte[] body = html.getBytes(StandardCharsets.UTF_8);
        OutputStream out = s.getOutputStream();
        out.write(((back ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + "\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
                + "Referrer-Policy: no-referrer\r\nContent-Length: " + body.length + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        out.write(body);
        out.flush();
    }

    private static byte[] bytes(SecureRandom r, int n) { byte[] b = new byte[n]; r.nextBytes(b); return b; }
    private static String b64(byte[] b) { return Base64.getUrlEncoder().withoutPadding().encodeToString(b); }
}
