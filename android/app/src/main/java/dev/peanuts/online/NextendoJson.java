package dev.peanuts.online;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Nextendo's answers and the account records as plain maps, lists, strings, numbers and booleans: plain Java, so the account's rules run on the JVM against a
 * fake server (NextendoAccountJvmTest). An answer is untrusted: at most {@link #MAX_CHARS} characters and {@link #MAX_DEPTH} levels, and each field is read
 * with its type and a limit; a field of another type, or past its limit, reads as missing.
 */
final class NextendoJson {
    private NextendoJson() {}

    static final int MAX_CHARS = 1 << 20, MAX_DEPTH = 24;

    /** The text as an object; null when it is no JSON object, or past the limits */
    @SuppressWarnings("unchecked")
    static Map<String, Object> object(String text) {
        if (text == null || text.length() > MAX_CHARS) return null;
        try {
            int[] at = {0};
            Object v = value(text, at, 0);
            skip(text, at);
            return at[0] == text.length() && v instanceof Map ? (Map<String, Object>) v : null;
        } catch (IllegalArgumentException e) {
            return null;
        }
    }

    // ---- Typed reads: a missing field, another type or a longer value is none ----

    static String str(Map<String, Object> m, String k, int max) { Object v = m == null ? null : m.get(k); return v instanceof String && ((String) v).length() <= max ? (String) v : null; }
    static long num(Map<String, Object> m, String k, long none) { Object v = m == null ? null : m.get(k); return v instanceof Long ? (Long) v : none; }
    static boolean bool(Map<String, Object> m, String k, boolean none) { Object v = m == null ? null : m.get(k); return v instanceof Boolean ? (Boolean) v : none; }
    @SuppressWarnings("unchecked")
    static Map<String, Object> obj(Map<String, Object> m, String k) { Object v = m == null ? null : m.get(k); return v instanceof Map ? (Map<String, Object>) v : null; }
    /** A list field, or an empty list */
    static List<Object> list(Map<String, Object> m, String k) { Object v = m == null ? null : m.get(k); return v instanceof List ? Collections.unmodifiableList((List<?>) v) : Collections.emptyList(); }
    /**
     * A string field shown to the player as plain text: control characters and invisible format marks (direction overrides, zero-width marks) taken out,
     * trimmed, at most max characters; null when missing, of another type, longer than 4 times max to begin with, or empty after that
     */
    static String text(Map<String, Object> m, String k, int max) {
        String s = str(m, k, max * 4);
        if (s == null) return null;
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < s.length(); ) {
            int cp = s.codePointAt(i);
            i += Character.charCount(cp);
            int t = Character.getType(cp);
            if (t == Character.CONTROL || t == Character.FORMAT || t == Character.UNASSIGNED || t == Character.PRIVATE_USE || t == Character.SURROGATE
                    || t == Character.LINE_SEPARATOR || t == Character.PARAGRAPH_SEPARATOR) continue;
            if (t == Character.SPACE_SEPARATOR || cp == 0x115F || cp == 0x1160 || cp == 0x2800 || cp == 0x3164 || cp == 0xFFA0) { b.append(' '); continue; }   // blank-looking: a space trim() sees, so a blank name is no name
            b.appendCodePoint(cp);
        }
        String out = b.toString().trim();
        if (out.codePointCount(0, out.length()) > max) out = out.substring(0, out.offsetByCodePoints(0, max)).trim();
        return out.isEmpty() ? null : out;
    }

    @SuppressWarnings("unchecked")
    static Map<String, Object> asObj(Object v) { return v instanceof Map ? (Map<String, Object>) v : null; }

    // ---- Writing (the account records, and the JSON bodies Peanuts sends) ----

    static String write(Object v) { StringBuilder b = new StringBuilder(); put(b, v); return b.toString(); }

    private static void put(StringBuilder b, Object v) {
        if (v == null) b.append("null");
        else if (v instanceof Map) {
            b.append('{');
            boolean first = true;
            for (Map.Entry<?, ?> e : ((Map<?, ?>) v).entrySet()) {
                if (!first) b.append(',');
                first = false;
                text(b, String.valueOf(e.getKey()));
                b.append(':');
                put(b, e.getValue());
            }
            b.append('}');
        } else if (v instanceof List) {
            b.append('[');
            boolean first = true;
            for (Object x : (List<?>) v) { if (!first) b.append(','); first = false; put(b, x); }
            b.append(']');
        } else if (v instanceof Boolean || v instanceof Long || v instanceof Integer) b.append(v);
        else text(b, v.toString());
    }

    private static void text(StringBuilder b, String s) {
        b.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') b.append('\\').append(c);
            else if (c < 0x20 || c == 0x2028 || c == 0x2029) b.append(String.format("\\u%04x", (int) c));
            else b.append(c);
        }
        b.append('"');
    }

    // ---- Reading ----

    private static void skip(String s, int[] at) { while (at[0] < s.length() && " \t\r\n".indexOf(s.charAt(at[0])) >= 0) at[0]++; }

    private static IllegalArgumentException bad(int at) { return new IllegalArgumentException("JSON at " + at); }

    private static Object value(String s, int[] at, int depth) {
        if (depth > MAX_DEPTH) throw bad(at[0]);
        skip(s, at);
        if (at[0] >= s.length()) throw bad(at[0]);
        char c = s.charAt(at[0]);
        if (c == '{') {
            Map<String, Object> m = new LinkedHashMap<>();
            at[0]++;
            skip(s, at);
            if (at[0] < s.length() && s.charAt(at[0]) == '}') { at[0]++; return m; }
            while (true) {
                skip(s, at);
                if (at[0] >= s.length() || s.charAt(at[0]) != '"') throw bad(at[0]);
                String k = string(s, at);
                skip(s, at);
                expect(s, at, ':');
                m.put(k, value(s, at, depth + 1));
                skip(s, at);
                if (at[0] < s.length() && s.charAt(at[0]) == ',') { at[0]++; continue; }
                expect(s, at, '}');
                return m;
            }
        }
        if (c == '[') {
            List<Object> l = new ArrayList<>();
            at[0]++;
            skip(s, at);
            if (at[0] < s.length() && s.charAt(at[0]) == ']') { at[0]++; return l; }
            while (true) {
                l.add(value(s, at, depth + 1));
                skip(s, at);
                if (at[0] < s.length() && s.charAt(at[0]) == ',') { at[0]++; continue; }
                expect(s, at, ']');
                return l;
            }
        }
        if (c == '"') return string(s, at);
        if (s.startsWith("true", at[0])) { at[0] += 4; return Boolean.TRUE; }
        if (s.startsWith("false", at[0])) { at[0] += 5; return Boolean.FALSE; }
        if (s.startsWith("null", at[0])) { at[0] += 4; return null; }
        int from = at[0];
        while (at[0] < s.length() && "+-0123456789.eE".indexOf(s.charAt(at[0])) >= 0) at[0]++;
        String n = s.substring(from, at[0]);
        if (!n.matches("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?")) throw bad(from);
        if (n.indexOf('.') < 0 && n.indexOf('e') < 0 && n.indexOf('E') < 0 && n.length() < 19) return Long.parseLong(n);
        return Double.parseDouble(n);   // a fraction, an exponent, or past a long: never an ID or a time
    }

    private static void expect(String s, int[] at, char c) {
        if (at[0] >= s.length() || s.charAt(at[0]) != c) throw bad(at[0]);
        at[0]++;
    }

    private static String string(String s, int[] at) {
        StringBuilder b = new StringBuilder();
        at[0]++;
        while (true) {
            if (at[0] >= s.length()) throw bad(at[0]);
            char c = s.charAt(at[0]++);
            if (c == '"') return b.toString();
            if (c != '\\') { b.append(c); continue; }
            if (at[0] >= s.length()) throw bad(at[0]);
            char e = s.charAt(at[0]++);
            switch (e) {
                case 'n': b.append('\n'); break;
                case 'r': b.append('\r'); break;
                case 't': b.append('\t'); break;
                case 'b': b.append('\b'); break;
                case 'f': b.append('\f'); break;
                case '"': case '\\': case '/': b.append(e); break;
                case 'u':
                    if (at[0] + 4 > s.length() || !s.substring(at[0], at[0] + 4).matches("[0-9a-fA-F]{4}")) throw bad(at[0]);
                    b.append((char) Integer.parseInt(s.substring(at[0], at[0] + 4), 16));
                    at[0] += 4;
                    break;
                default: throw bad(at[0]);
            }
        }
    }
}
