package dev.nxnative.android;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.function.BooleanSupplier;

/**
 * PEANUTS: a file of a game's own RomFS for dev.peanuts.mods (a mod port that edits the game's own text archives, dev.peanuts.mods.ModPort), in upstream's
 * launcher package as CheatsBridge: Pack, Nup and DumpLayout are package-private. The RomFS is the one the built game plays (Pack.romfsPath): a dump folder's,
 * or a .nup's package.
 */
public final class GameFilesBridge {
    private GameFilesBridge() {}

    /** The most one read of a game played from its NSP or XCI files gives (the importer's one-shot read caps it, nximport_jni.c readRomfsFile) */
    static final int DIRECT_MAX = 16 << 20;

    /**
     * A whole RomFS file of the game the pack in packDir was built from (game: its dump folder or .nup); null when the game has no such file. keys loads the
     * player's keys into the importer for a game played from its NSP or XCI files (dev.peanuts.ui.ImporterPort.ensureKeys), false when they do not load
     */
    public static byte[] romfsFile(File game, File packDir, String path, BooleanSupplier keys) throws IOException {
        String romfs = Pack.read(packDir).romfsPath(game);
        if (romfs == null) throw new IOException("the game's RomFS is not there");
        // PEANUTS (#1552): a game played from its NSP or XCI files (Load NSP / XCI directly) has the RomFS nsp:<base>[|<update>], which the importer reads.
        // Nup.parse took it for a .nup (it ends in .nsp), so every mod a port installs failed with "nsp:<base>|<update> is not a file".
        // The importer reads it only with the player's keys, which this process may not have loaded yet (a fresh app start whose library came from its cache):
        // loaded first, and a read that fails for any reason but a file the game lacks stops the install, or the port would install without its edits.
        // A file the read cannot give whole is refused, never edited cut short
        if (romfs.startsWith("nsp:")) {
            if (!keys.getAsBoolean())
                throw new IOException("Your keys did not load, so the game's NSP or XCI files cannot be read. Pick your keys in Settings › Console › Keys, then try again.");
            byte[] b = dev.peanuts.build.NspDirect.readRomfsFileOrFail(romfs, path, DIRECT_MAX);
            if (b != null && b.length >= DIRECT_MAX)
                throw new IOException(path + " of the game is " + (DIRECT_MAX >> 20) + " MB or more, more than the app reads at once from NSP or XCI files. Turn off"
                        + " Load NSP / XCI directly (Settings › Library), build the game again, then try again.");
            return b;
        }
        Nup.Ref r = Nup.parse(romfs);
        if (r == null) {
            File f = new File(romfs, path);
            return f.isFile() ? Files.readAllBytes(f.toPath()) : null;
        }
        Nup nup = Nup.open(new File(r.path));
        Nup.Pkg p = r.selector == null ? nup.newest() : nup.find(r.selector);
        if (p == null) throw new IOException(romfs + ": no such package");
        Nup.Node x = nup.lookup(p, (r.sub.isEmpty() ? "romfs" : r.sub) + "/" + path);
        return x == null || x.dir ? null : nup.read(x, -1);
    }
}
