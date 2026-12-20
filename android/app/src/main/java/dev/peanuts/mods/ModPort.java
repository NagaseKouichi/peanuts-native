package dev.peanuts.mods;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * A port of a mod made for another version of a game (most often its 32-bit version, whose code cannot run here) onto the version this app plays: a recipe
 * from the game's profile, {@code dm/games/<title ID>/mod_ports/<name>.tsv}, says which files of the mod go where and which stay out. The mod's code never
 * comes along; what is ported are its files, laid out so the game this app plays reads them. Nothing of the mod is in the recipe: only paths, and the
 * conversion runs on the player's own copy of the mod at the install. Plain Java (no android.*), like {@link ModImporter}, which runs it.
 * <p>
 * A recipe is tab-separated rows, '#' starts a comment:
 * <ul>
 * <li>{@code name <text>}: the installed mod's name</li>
 * <li>{@code match <path>}: a file or folder the mod must have (every match row must hold) for the recipe to be its</li>
 * <li>{@code drop <pattern>}: files no move takes that stay out ({@code *} within one path part, {@code **} across parts)</li>
 * <li>{@code move <from> <to>}: a file to a new path, or with a trailing '/' a folder's files to a new folder. A source may go to several places; once
 *     moved it is not also kept at its own path. A source the mod does not have is skipped (a recipe names everything a mod may ship)</li>
 * <li>{@code text <archive> <msbt> <label> <text>}: a label of the game's own text, in its own SARC archive at that path ({@code *} for the language
 *     folder: each archive the mod ships there), set to text, where {@code {mod <msbt> <label>}} is a text of the mod's archive at the same path and
 *     {@code {game <msbt> <label>}} one of the game's (as it was before the port changed anything), either followed by {@code plain} for the text
 *     without its control tags, and {@code {tag <msbt> <label> <n>}} the n-th control tag of one of the game's (nothing when it has fewer: a name in
 *     the game's own font size tags). A label the game's file does not have is added ({@link Msbt#add}). A row whose text names something neither has is skipped. The mod's own archive does not replace the game's: a mod for
 *     another version ships that version's archives, and the game's own carry this version's texts</li>
 * <li>{@code texture <archive> <inner archive> <texture> <mod texture>}: a texture in a BNTX file of an archive inside the game's own archive takes
 *     the texture of the mod's archive at the same path ({@link Bntx#copyTexture} in the game's texture's space, else {@link Bntx#replaceTexture}: any size)</li>
 * <li>{@code pane <archive> <inner archive> <pane>}: the pane of that name in the layout of an archive inside the game's own archive takes the place, size
 *     and scale it has in the mod's archive at the same path ({@link Bflyt#placePane}), and moves as it does there ({@link Bflan#movePane}, the animation of
 *     the same file name): a picture of the mod that has another size than the game's</li>
 * <li>{@code newtexture <archive> <inner archive> <texture> <mod file> <mod texture>}: the BNTX file of an archive inside the game's own archive gets a
 *     new texture, a copy of the mod's texture from a file of the mod: a BNTX file, or an archive that holds an archive of the inner archive's name
 *     ({@link Bntx#addTexture})</li>
 * <li>{@code frame <archive> <inner archive> <pane> <frame> <texture>}: the layout animations of an archive inside the game's own archive that pick
 *     the pane's texture by frame show that texture at that frame ({@link Bflan}), as a layout shows a cup's icon at the frame of its cup</li>
 * <li>{@code member <archive> <inner archive>}: an archive inside the game's own archive is the mod's archive of that name in the mod's archive at the same
 *     path, whole: a layout of the mod that adds panes the game's code fills (CTGP Deluxe's lap counter with its speedometer). The game's other inner
 *     archives stay its own</li>
 * <li>{@code textpane <archive> <inner archive> <name> <source inner archive> <source pane> <x> <y> <height> <text> [left]}: the layout of an archive
 *     inside the game's own archive gets a text pane called name, a copy of the text pane of another archive's layout there in the game's font, its right
 *     bottom corner (with {@code left} its left one, with room for a line the game's host fills) at x, y from the layout's centre, its font height, white,
 *     showing text ({@link Bflyt#addText}): a line the game's code knows nothing of, such as who made the port</li>
 * <li>{@code song <stream> <A or B> <N or F> <title> <composer>}: the title and composer of a race's music (its stream's name, its version, N for the
 *     race or F for a last lap with a music of its own), as a text row's text, in every language the mod has; written as {@code romfs/Peanuts/songs.tsv}
 *     for the game's host. A row whose text names something neither archive has is skipped in that language</li>
 * <li>{@code cup <name label> <icon name> <folder 1> <folder 2> <folder 3> <folder 4>} and {@code track <folder> <name label> <prefix label or ->
 *     <sound bank track>}: the mod's extra cups for a game this app adds cups to (Mario Kart 8 Deluxe), in page order, each with the name its icon
 *     files go by in the race and its four tracks (files and folders the port keeps), written as {@code romfs/Peanuts/cups.tsv} (the cup rows, then
 *     each cup's track rows) with the game's texts: their labels are text rows. A track whose folder has no sound bank list of its own
 *     ({@code Course_<folder>.barslist}) gets its sound bank track's from the game ({@link #gamefiles})</li>
 * <li>{@code menutext <pane> <label>}: the main menu's text pane (added with a textpane row) shows the game text of that label (added with text rows,
 *     in every language) in the game's language; written into the extra cups table for the game's host, at most one</li>
 * <li>{@code gamefile <game path> <to>}: a file of the game's own RomFS (its path there) at a path of the port, as a mod made for another version took
 *     one of the game's files by its own code (a track that plays another track's music)</li>
 * </ul>
 * Paths are relative to the mod's root, the folder that holds its {@code romfs/} and {@code exefs/}. Every other file of the mod keeps its path.
 * <p>
 * A recipe comes as a mod kit ({@code dev.peanuts.build.ModKits}, peanuts-docs/development/BUILD-KITS.md "Mod kits"): the APK brings each port's newest, and a newer one can
 * come from the kits release. So a recipe never decides what is code: a port writes files of the game's RomFS only ({@link #data}), whatever its rows say.
 */
public final class ModPort {
    /**
     * What a recipe can ask of this app (a kit names the level it needs; an older app keeps its earlier kit). ROWS are the row kinds each level brought, the
     * first level's first; a new row kind, or a row that needs something new of the game's host, is one level more (peanuts/scripts/kits.py reads ROWS)
     */
    static final String[] ROWS = {"name match drop move text texture gamefile", "newtexture frame cup track pane textpane member menutext song"};
    public static final int LEVEL = ROWS.length;

    public final String file, name;
    /** The kit it comes from (ModKits): its version and the kit's SHA-256; empty for a recipe read by itself */
    public String version = "", sha256 = "";
    private final List<String> match = new ArrayList<>();
    private final List<Pattern> drop = new ArrayList<>();
    private final List<String[]> move = new ArrayList<>();
    private final List<String[]> edit = new ArrayList<>();   // text, texture, newtexture, frame, pane, textpane and member rows: {kind, archive, ...}
    private final List<String[]> gamefile = new ArrayList<>();
    private final List<String[]> cups = new ArrayList<>(), tracks = new ArrayList<>(), menutext = new ArrayList<>(), songs = new ArrayList<>();
    /** Where a port's extra cups go (read by the game's host) */
    public static final String CUPS = "romfs/Peanuts/cups.tsv";
    /** Where a port's song texts go (read by the game's host): language folder, stream name, version, kind, title, composer */
    public static final String SONGS = "romfs/Peanuts/songs.tsv";

    /** The game's own RomFS files (the port reads the archives it edits from them) */
    public interface GameFiles { byte[] read(String romfsPath) throws IOException; }

    private ModPort(String file, String name) { this.file = file; this.name = name; }

    /** A recipe's text; IOException names the row a recipe cannot have (the profile's own file: a test keeps every shipped recipe readable) */
    public static ModPort parse(String file, String text) throws IOException {
        String name = null;
        List<String[]> rows = new ArrayList<>();
        int n = 0;
        for (String line : text.split("\n", -1)) {
            n++;
            int hash = line.indexOf('#');
            String l = (hash >= 0 ? line.substring(0, hash) : line).replace("\r", "");
            if (l.trim().isEmpty()) continue;
            String[] c = l.split("\t", -1);
            for (int i = 0; i < c.length; i++) c[i] = c[i].trim();
            int want = c[0].matches("move|gamefile|member|menutext") ? 3 : c[0].equals("pane") ? 4 : c[0].matches("text|texture|track") ? 5 : c[0].matches("newtexture|frame|song") ? 6
                    : c[0].equals("cup") ? 7 : c[0].equals("textpane") ? c.length == 11 && c[10].equals("left") ? 11 : 10 : 2;
            // a text row's text may be empty: the label then shows nothing
            if (!(" " + String.join(" ", ROWS) + " ").contains(" " + c[0] + " ") || c.length != want || c[1].isEmpty()
                    || (c[0].equals("song") && !(c[1].matches("[A-Za-z0-9_]{1,31}") && c[2].matches("[AB]") && c[3].matches("[NF]") && !c[4].isEmpty()))
                    || (!c[0].equals("text") && c[want - 1].isEmpty()) || c[1].contains("..") || (c[0].equals("frame") && !c[4].matches("\\d{1,4}"))
                    || (c[0].equals("track") && !(c[1] + " " + c[4]).matches("[A-Za-z0-9_]{1,31} [A-Za-z0-9_]{1,31}"))   // both name files the port writes
                    || (c[0].equals("menutext") && !(c[1].matches("[A-Za-z0-9_]{1,23}") && c[2].matches("\\d{1,9}")))
                    || (c[0].equals("textpane") && !(c[6] + " " + c[7] + " " + c[8]).matches("-?\\d{1,4}(\\.\\d+)? -?\\d{1,4}(\\.\\d+)? \\d{1,3}(\\.\\d+)?")))
                throw new IOException(file + ":" + n + ": not a recipe row: " + line.trim());
            String to = c[0].matches("move|gamefile") ? c[2] : c[0].matches("text|texture") ? c[1] : null;
            if (to != null && !data(to)) throw new IOException(file + ":" + n + ": " + to + ": a port writes files of the game's RomFS only, never code");
            if (c[0].equals("name")) name = c[1]; else rows.add(c);
        }
        if (name == null) throw new IOException(file + ": no name row");
        ModPort p = new ModPort(file, name);
        for (String[] c : rows) {
            if (c[0].equals("match")) p.match.add(c[1]);
            else if (c[0].equals("drop")) p.drop.add(glob(c[1]));
            else if (c[0].equals("move")) p.move.add(new String[] {c[1], c[2]});
            else if (c[0].equals("gamefile")) p.gamefile.add(new String[] {c[1], c[2]});
            else if (c[0].equals("cup")) p.cups.add(c);
            else if (c[0].equals("track")) p.tracks.add(c);
            else if (c[0].equals("song")) p.songs.add(c);
            else if (c[0].equals("menutext")) { if (!p.menutext.isEmpty()) throw new IOException(file + ": two menutext rows"); p.menutext.add(c); }
            else p.edit.add(c);
        }
        if (p.match.isEmpty()) throw new IOException(file + ": no match row");
        java.util.Set<String> folders = new java.util.HashSet<>();
        for (String[] c : p.cups) for (int i = 3; i < 7; i++) if (!folders.add(c[i]) || p.track(c[i]) == null) throw new IOException(file + ": cup " + c[1] + ": no track row for " + c[i] + " or a track twice");
        for (String[] t : p.tracks) if (!folders.remove(t[1])) throw new IOException(file + ": track " + t[1] + " is in no cup or has two rows");
        return p;
    }

    /**
     * Whether a path may be one a port writes: a file of the game's RomFS, never code (Skyline's plugins are in romfs/, and a .nro is one wherever it is).
     * A mod's own files are held to it too ({@link #plan}), so a recipe that forgets to drop the mod's code does not bring it along
     */
    static boolean data(String rel) {
        if (!rel.startsWith("romfs/") || rel.indexOf('\\') >= 0) return false;
        for (String part : (rel.endsWith("/") ? rel.substring(0, rel.length() - 1) : rel).split("/", -1)) if (part.isEmpty() || part.equals(".") || part.equals("..")) return false;
        String low = rel.toLowerCase(Locale.ROOT);
        return !low.startsWith("romfs/skyline/") && !low.matches(".*\\.(nro|nso|npdm|nsp|so|py|ips|elf|dll)");
    }

    /** The port's name in its game's profile and its kits: its recipe's file name without .tsv */
    public String id() { return file.endsWith(".tsv") ? file.substring(0, file.length() - 4) : file; }

    /** The recipes of a game in a zip that has them at dm/games/&lt;title ID&gt;/mod_ports/ (a mod kit) */
    public static List<ModPort> load(InputStream toolsZip, String titleId) throws IOException {
        String up = titleId.toUpperCase(Locale.ROOT);
        String dir = "dm/games/" + up + "/mod_ports/";
        String kitDir = "dm/games/" + up + "/mod_ports/";   // kit format
        List<ModPort> out = new ArrayList<>();
        try (ZipInputStream z = new ZipInputStream(toolsZip)) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                String n = e.getName();
                String base = n.startsWith(dir) ? dir : n.startsWith(kitDir) ? kitDir : null;
                if (e.isDirectory() || base == null || !n.endsWith(".tsv") || n.indexOf('/', base.length()) >= 0) continue;
                BufferedReader r = new BufferedReader(new InputStreamReader(z, StandardCharsets.UTF_8));
                StringBuilder b = new StringBuilder();
                for (String line; (line = r.readLine()) != null; ) b.append(line).append('\n');
                out.add(parse(n.substring(base.length()), b.toString()));
            }
        }
        return out;
    }

    /** The first recipe whose every match row the mod has; null: none is this mod's */
    public static ModPort find(List<ModPort> ports, File root) {
        if (ports == null || root == null) return null;
        java.util.Set<String> has = files(root).keySet();
        for (ModPort p : ports) if (p.matches(has)) return p;
        return null;
    }

    /** Whether a mod with these files (paths relative to its root) is this port's: it has every match row's file or folder */
    boolean matches(java.util.Set<String> has) {
        for (String m : match) {
            String dir = m.endsWith("/") ? m : m + "/";
            boolean found = has.contains(m);
            for (java.util.Iterator<String> i = has.iterator(); !found && i.hasNext(); ) found = i.next().startsWith(dir);
            if (!found) return false;
        }
        return true;
    }

    /** A mod's files by their paths relative to its root */
    static java.util.TreeMap<String, File> files(File root) {
        java.util.TreeMap<String, File> files = new java.util.TreeMap<>();
        list(root, "", files);
        return files;
    }

    /** What the ported mod holds: its path → the mod's file it comes from, in a stable order. The mod's own folder is only read */
    public Map<String, File> plan(File root) {
        Map<String, File> files = files(root), out = new LinkedHashMap<>();
        for (Map.Entry<String, String> e : plan(files.keySet()).entrySet()) out.put(e.getKey(), files.get(e.getValue()));
        return out;
    }

    /** The same by names alone: the ported mod's path → the mod's path it comes from. Code is never among them ({@link #data}) */
    Map<String, String> plan(java.util.Collection<String> files) {
        Map<String, String> out = new LinkedHashMap<>();
        java.util.Set<String> moved = new java.util.HashSet<>();
        for (String[] m : move) {
            boolean folder = m[0].endsWith("/");
            for (String rel : files) {
                if (folder ? !rel.startsWith(m[0]) : !rel.equals(m[0])) continue;
                String to = folder ? m[1] + rel.substring(m[0].length()) : m[1];
                moved.add(rel);
                if (data(to)) out.put(to, rel);
            }
        }
        for (String rel : files) if (!moved.contains(rel) && !dropped(rel) && data(rel)) out.putIfAbsent(rel, rel);
        return out;
    }

    private String[] track(String folder) {
        for (String[] t : tracks) if (t[1].equals(folder)) return t;
        return null;
    }

    /** The extra cups table (UTF-8, tab-separated): the cup rows in page order, then each cup's track rows; null without cup rows */
    public byte[] cups() {
        if (cups.isEmpty()) return null;
        StringBuilder b = new StringBuilder("# ").append(name).append(": extra cups (cup <name label> <icon name> <4 track folders>, track <folder> <name label> <prefix label or -> <sound bank track>)\n");
        for (String[] c : cups) b.append(String.join("\t", c)).append('\n');
        for (String[] c : cups) for (int i = 3; i < 7; i++) b.append(String.join("\t", track(c[i]))).append('\n');
        for (String[] c : menutext) b.append(String.join("\t", c)).append('\n');
        return b.toString().getBytes(StandardCharsets.UTF_8);
    }

    private static final Pattern REF = Pattern.compile("\\{(mod|game|tag) ([^ }]+) ([^ }]+)(?: (\\d{1,3}|plain))?\\}");

    /**
     * The game's own archives the text, texture, newtexture and frame rows change, changed: their path in the mod → their bytes, which the install
     * writes over whatever the plan put there, and the extra cups table ({@link #CUPS}). Empty without the game's files (game null): the port's other
     * files still install, the game's archives stay its own, and there are no extra cups (their names would be missing).
     */
    public Map<String, byte[]> edits(File root, GameFiles game) throws IOException { return edits(files(root), game); }

    /** The same with the mod's files where they are now (an installed port keeps some beside its own, {@link PortInstall}) */
    Map<String, byte[]> edits(Map<String, File> files, GameFiles game) throws IOException {
        Map<String, byte[]> out = new LinkedHashMap<>();
        if (game == null) return out;
        if (!cups.isEmpty()) out.put(CUPS, cups());
        if (edit.isEmpty() && songs.isEmpty()) return out;
        StringBuilder songText = new StringBuilder();
        for (String path : files.keySet()) {
            List<String[]> rows = new ArrayList<>();
            for (String[] r : edit) if (glob(r[1]).matcher(path).matches()) rows.add(r);
            String lang = !songs.isEmpty() && path.matches("romfs/UI/[A-Za-z]{4}/message\\.sarc") ? path.substring(9, 13) : null;
            if ((rows.isEmpty() && lang == null) || !data(path)) continue;
            byte[] own = game.read(path.substring("romfs/".length()));
            if (own == null) continue;
            Sarc mine = Sarc.read(own), gameSarc = Sarc.read(own), theirs = Sarc.read(java.nio.file.Files.readAllBytes(files.get(path).toPath()));
            Map<String, Msbt> edited = new LinkedHashMap<>(), before = new java.util.HashMap<>(), mod = new java.util.HashMap<>();
            Map<String, Sarc> inner = new LinkedHashMap<>(), innerMod = new java.util.HashMap<>();
            java.util.Set<String> innerEdited = new java.util.LinkedHashSet<>();
            boolean replaced = false;   // a member row took the mod's inner archive
            for (String[] row : rows) {
                if (row[0].equals("texture")) {
                    if (texture(inner(mine, row[2], inner), inner(theirs, row[2], innerMod), row[3], row[4])) innerEdited.add(row[2]);
                    continue;
                }
                if (row[0].equals("newtexture")) {
                    if (newTexture(inner(mine, row[2], inner), modTexture(files.get(row[4]), row[2], row[5]), row[3], row[5])) innerEdited.add(row[2]);
                    continue;
                }
                if (row[0].equals("member")) {
                    Sarc.Entry to = mine.get(row[2]), from = theirs.get(row[2]);
                    if (to != null && from != null && !java.util.Arrays.equals(to.data, from.data)) { to.data = from.data; inner.remove(row[2]); innerEdited.remove(row[2]); replaced = true; }
                    continue;
                }
                if (row[0].equals("pane")) {
                    if (pane(inner(mine, row[2], inner), inner(theirs, row[2], innerMod), row[3])) innerEdited.add(row[2]);
                    continue;
                }
                if (row[0].equals("textpane")) {
                    if (textPane(inner(mine, row[2], inner), inner(mine, row[4], inner), row)) innerEdited.add(row[2]);
                    continue;
                }
                if (row[0].equals("frame")) {
                    if (frame(inner(mine, row[2], inner), row[3], Integer.parseInt(row[4]), row[5])) innerEdited.add(row[2]);
                    continue;
                }
                String[] r = {row[1], row[2], row[3], row[4]};
                Msbt target = msbt(mine, r[1], edited);
                if (target == null) continue;
                byte[] v = resolve(r[3], target, theirs, mod, gameSarc, before);
                if (v != null) target.add(r[2], v);
            }
            Msbt enc = lang == null ? null : msbt(gameSarc, "Common.msbt", before);
            if (enc != null)
                for (String[] s : songs) {
                    byte[] title = resolve(s[4], enc, theirs, mod, gameSarc, before), by = resolve(s[5], enc, theirs, mod, gameSarc, before);
                    if (title == null || by == null) continue;   // a text one of the archives lacks: no line for it
                    songText.append(String.join("\t", lang, s[1], s[2], s[3], line(enc.decode(title)), line(enc.decode(by)))).append('\n');
                }
            if (edited.isEmpty() && innerEdited.isEmpty() && !replaced) continue;
            for (Map.Entry<String, Msbt> e : edited.entrySet()) mine.get(e.getKey()).data = e.getValue().write();
            for (String n : innerEdited) { Sarc.Entry e = mine.get(n); e.data = yaz0Like(e.data, inner.get(n).write()); }
            out.put(path, yaz0Like(own, mine.write()));
        }
        if (songText.length() > 0) out.put(SONGS, songText.toString().getBytes(StandardCharsets.UTF_8));
        return out;
    }

    /** A row's text with its {mod ...}, {game ...} and {tag ...} references filled in, in enc's encoding; null: one of them is missing */
    private static byte[] resolve(String text, Msbt enc, Sarc theirs, Map<String, Msbt> mod, Sarc game, Map<String, Msbt> before) throws IOException {
        java.io.ByteArrayOutputStream v = new java.io.ByteArrayOutputStream();
        java.util.regex.Matcher m = REF.matcher(text);
        int at = 0;
        while (m.find()) {
            byte[] lit = enc.encode(text.substring(at, m.start()));
            v.write(lit, 0, lit.length);
            Msbt src = m.group(1).equals("mod") ? msbt(theirs, m.group(2), mod) : msbt(game, m.group(2), before);
            boolean tag = m.group(1).equals("tag");
            String opt = m.group(4) == null ? "" : m.group(4);
            byte[] t = src == null || tag == (opt.isEmpty() || opt.equals("plain")) ? null : tag ? src.tag(m.group(3), Integer.parseInt(opt))
                    : opt.isEmpty() ? src.get(m.group(3)) : opt.equals("plain") ? src.plain(m.group(3)) : null;
            if (t == null) return null;
            v.write(t, 0, t.length);
            at = m.end();
        }
        byte[] lit = enc.encode(text.substring(at));
        v.write(lit, 0, lit.length);
        return v.toByteArray();
    }

    /** A text as one line of a table */
    private static String line(String s) { return s.replaceAll("[\\p{Cntrl}\\s]+", " ").trim(); }

    /** The gamefile rows' files, written under dest one at a time (music: MBs each), and the sound banks of the extra tracks without their own: the
     *  bank track's list under the track's name, its bank under both names (the list names it by the bank track's) and its Course.bars. A file the game
     *  does not have is skipped. Nothing without game files. Their paths */
    public java.util.Set<String> gamefiles(GameFiles game, File dest) throws IOException { return gamefiles(game, dest, files(dest).keySet()); }

    /** The same beside a port's files that are not at dest (planned: their paths) */
    java.util.Set<String> gamefiles(GameFiles game, File dest, java.util.Set<String> planned) throws IOException {
        java.util.Set<String> out = new java.util.LinkedHashSet<>();
        if (game == null) return out;
        for (String[] g : gamefile) copy(game, g[0], dest, g[1], out);
        for (String[] t : tracks) {
            String to = "romfs/Course/" + t[1] + "/", from = "Course/" + t[4] + "/", list = to + "Course_" + t[1] + ".barslist";
            if (planned.contains(list) || out.contains(list)) continue;   // its own bank
            copy(game, from + "Course_" + t[4] + ".barslist", dest, list, out);
            copy(game, from + "Course_" + t[4] + ".bars", dest, to + "Course_" + t[4] + ".bars", out);
            copy(game, from + "Course_" + t[4] + ".bars", dest, to + "Course_" + t[1] + ".bars", out);
            copy(game, from + "Course.bars", dest, to + "Course.bars", out);
        }
        return out;
    }

    /** A file of the game's RomFS at a path under dest; nothing when the game has no such file */
    private static void copy(GameFiles game, String from, File dest, String to, java.util.Set<String> out) throws IOException {
        byte[] b = game.read(from);
        if (b == null) return;
        File t = new File(dest, to);
        java.nio.file.Files.createDirectories(t.getParentFile().toPath());
        java.nio.file.Files.write(t.toPath(), b);
        out.add(to);
    }

    /** b, Yaz0-wrapped (stored) when like was a Yaz0 stream */
    private static byte[] yaz0Like(byte[] like, byte[] b) {
        return like.length > 4 && like[0] == 'Y' && like[1] == 'a' && like[2] == 'z' && like[3] == '0' ? Sarc.yaz0Stored(b) : b;
    }

    /** An archive inside an archive, read once per cache; null when there is no such file or it is no archive */
    private static Sarc inner(Sarc s, String name, Map<String, Sarc> cache) {
        if (cache.containsKey(name)) return cache.get(name);
        Sarc.Entry e = s.get(name);
        Sarc in;
        try { in = e == null ? null : Sarc.read(e.data); } catch (IOException x) { in = null; }
        cache.put(name, in);
        return in;
    }

    /** The BNTX file in mine that has the texture called name takes theirs' texture called from (in whichever of its BNTX files has it) */
    private static boolean texture(Sarc mine, Sarc theirs, String name, String from) throws IOException {
        if (mine == null || theirs == null) return false;
        for (Sarc.Entry t : mine.files) {
            if (Bntx.find(Sarc.yaz0(t.data), name) < 0) continue;
            for (Sarc.Entry f : theirs.files) {
                byte[] src = Sarc.yaz0(f.data);
                if (Bntx.find(src, from) < 0) continue;
                byte[] dst = Sarc.yaz0(t.data).clone();
                if (!Bntx.copyTexture(dst, name, src, from)) dst = Bntx.replaceTexture(dst, name, src, from);
                if (dst == null) return false;
                t.data = yaz0Like(t.data, dst);
                return true;
            }
        }
        return false;
    }

    /** The mod's BNTX file (f itself, or one inside its archive called inner, where f is an archive) that has the texture called name; null: none */
    private static byte[] modTexture(File f, String inner, String name) throws IOException {
        if (f == null || !f.isFile()) return null;
        byte[] b = Sarc.yaz0(java.nio.file.Files.readAllBytes(f.toPath()));
        if (Bntx.find(b, name) >= 0) return b;
        Sarc in;
        try { in = inner(Sarc.read(b), inner, new java.util.HashMap<>()); } catch (IOException x) { return null; }
        if (in != null) for (Sarc.Entry e : in.files) { byte[] t = Sarc.yaz0(e.data); if (Bntx.find(t, name) >= 0) return t; }
        return null;
    }

    /** The (first) BNTX file in mine gets source's texture from as name; false when it has no BNTX file, already has name, or source has no such texture */
    private static boolean newTexture(Sarc mine, byte[] source, String name, String from) throws IOException {
        if (mine == null || source == null) return false;
        for (Sarc.Entry t : mine.files) {
            byte[] b = Sarc.yaz0(t.data);
            if (b.length < 4 || b[0] != 'B' || b[1] != 'N' || b[2] != 'T' || b[3] != 'X') continue;
            byte[] added = Bntx.addTexture(b, name, source, from);
            if (added == null) return false;
            t.data = yaz0Like(t.data, added);
            return true;
        }
        return false;
    }

    /** The layout animations in mine with a texture pattern curve of pane show texture at frame; false when none has one */
    private static boolean frame(Sarc mine, String pane, int frame, String texture) throws IOException {
        if (mine == null) return false;
        boolean any = false;
        for (Sarc.Entry t : mine.files) {
            Bflan f = animation(t.data);
            if (f == null || !f.patternKey(pane, frame, texture)) continue;
            t.data = yaz0Like(t.data, f.write());
            any = true;
        }
        return any;
    }

    /** The layout's pane called name in mine takes its place, size and scale in theirs, and its curves there; false when either layout has no such pane */
    private static boolean pane(Sarc mine, Sarc theirs, String name) throws IOException {
        Sarc.Entry target = layout(mine), from = layout(theirs);
        if (target == null || from == null) return false;
        byte[] out = Bflyt.read(Sarc.yaz0(target.data)).placePane(Bflyt.read(Sarc.yaz0(from.data)), name);
        if (out == null) return false;
        target.data = yaz0Like(target.data, out);
        for (Sarc.Entry t : mine.files)
            for (Sarc.Entry f : theirs.files) {
                if (f.hash != t.hash) continue;
                Bflan a = animation(t.data), b = animation(f.data);
                if (a != null && b != null && a.movePane(b, name)) t.data = yaz0Like(t.data, a.write());
            }
        return true;
    }

    /** A layout animation with a content section; null: data is none */
    private static Bflan animation(byte[] data) throws IOException {
        byte[] b = Sarc.yaz0(data);
        if (b.length < 4 || b[0] != 'F' || b[1] != 'L' || b[2] != 'A' || b[3] != 'N') return null;
        try { return Bflan.read(b); } catch (IOException x) { return null; }
    }

    /** The layout in mine gets a text pane, a copy of one of the layout in source (row: textpane, archive, inner archive, name, source inner archive,
     *  source pane, x, y, height, text); false when either has no layout or the pane cannot be added */
    private static boolean textPane(Sarc mine, Sarc source, String[] row) throws IOException {
        Sarc.Entry target = layout(mine), from = layout(source);
        if (target == null || from == null) return false;
        byte[] out = Bflyt.read(Sarc.yaz0(target.data)).addText(Bflyt.read(Sarc.yaz0(from.data)), row[5], row[3],
                Float.parseFloat(row[6]), Float.parseFloat(row[7]), Float.parseFloat(row[8]), row[9], row.length == 11);
        if (out == null) return false;
        target.data = yaz0Like(target.data, out);
        return true;
    }

    /** An archive's (first) layout file; null: none */
    private static Sarc.Entry layout(Sarc s) throws IOException {
        if (s == null) return null;
        for (Sarc.Entry e : s.files) {
            byte[] b = Sarc.yaz0(e.data);
            if (b.length > 4 && b[0] == 'F' && b[1] == 'L' && b[2] == 'Y' && b[3] == 'T') return e;
        }
        return null;
    }

    /** An archive's message file, read once per cache; null when the archive has no such file */
    private static Msbt msbt(Sarc s, String name, Map<String, Msbt> cache) throws IOException {
        Msbt m = cache.get(name);
        if (m != null) return m;
        Sarc.Entry e = s.get(name);
        if (e == null) return null;
        m = Msbt.read(e.data);
        cache.put(name, m);
        return m;
    }

    private boolean dropped(String rel) {
        for (Pattern p : drop) if (p.matcher(rel).matches()) return true;
        return false;
    }

    private static void list(File dir, String prefix, Map<String, File> out) {
        File[] kids = dir.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) list(k, prefix + k.getName() + "/", out);
            else out.put(prefix + k.getName(), k);
        }
    }

    private static Pattern glob(String g) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < g.length(); i++) {
            char ch = g.charAt(i);
            if (ch == '*' && i + 1 < g.length() && g.charAt(i + 1) == '*') { b.append(".*"); i++; }
            else if (ch == '*') b.append("[^/]*");
            else b.append(Pattern.quote(String.valueOf(ch)));
        }
        return Pattern.compile(b.toString());
    }
}
