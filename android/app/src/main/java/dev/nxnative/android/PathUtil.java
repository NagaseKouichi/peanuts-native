package dev.nxnative.android;

import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;

import java.io.File;

/** A Storage Access Framework tree (or document) URI → the /storage path the host can open (All files access lets it read there). */
final class PathUtil {
    private PathUtil() {}

    static volatile Context app;   // the application (NxApp), for StorageManager: the callers give only a URI

    /** null when the tree is not on a local volume (a cloud provider, say). */
    static String treeToPath(Uri tree) {
        String id;
        try {
            id = DocumentsContract.getTreeDocumentId(tree);
        } catch (IllegalArgumentException e) {
            return null;
        }
        return idToPath(id);
    }

    /** A picked document (ACTION_OPEN_DOCUMENT: a .nup) → its path; null when it is not on a local volume or its provider gives no path (Recent, a MediaStore number) */
    static String documentToPath(Uri doc) {
        String id;
        try {
            id = DocumentsContract.getDocumentId(doc);
        } catch (IllegalArgumentException e) {
            return null;
        }
        return idToPath(id);
    }

    private static String idToPath(String id) {
        if (id == null) return null;
        if (id.startsWith("raw:")) return id.substring(4);   // the Downloads provider's direct paths
        if (id.startsWith("msf:")) {   // MediaStore ids: some devices put a path after the prefix
            String rest = id.substring(4);
            return rest.startsWith("/") ? rest : null;
        }
        int colon = id.indexOf(':');
        if (colon < 0) return null;
        String volume = id.substring(0, colon), rel = id.substring(colon + 1);
        String root;
        if (volume.equals("primary")) root = Environment.getExternalStorageDirectory().getAbsolutePath();
        else {   // an SD card or USB drive: its volume ID names its mount, or Android's list of volumes says where it is
            root = null;
            for (String p : new String[] {"/storage/" + volume, "/mnt/media_rw/" + volume, listedMount(volume)}) if (p != null && new File(p).isDirectory()) { root = p; break; }
            if (root == null) return null;
        }
        return Frontend.volumePath(root, rel);   // relative to the volume, or (some pickers) the whole path
    }

    /** Where StorageManager says the volume with this ID is mounted (issue #614: some phones have a USB drive over OTG under neither path above); null when it is not mounted */
    private static String listedMount(String volume) {
        Context c = app;
        StorageManager sm = c == null ? null : c.getSystemService(StorageManager.class);
        if (sm != null) for (StorageVolume v : sm.getStorageVolumes()) {
            File dir = v.getDirectory();   // null while it is not mounted
            if (dir != null && volume.equalsIgnoreCase(v.getUuid())) return dir.getPath();
        }
        return null;
    }

    /** What a folder picker says when treeToPath gives no path: a folder on an SD card or USB drive the app cannot read yet (some phones show the drive a
     *  moment after it is plugged in, issue #614), else a folder off the phone's storage */
    static String refused(Uri tree) {
        String id = null;
        try {
            id = DocumentsContract.getTreeDocumentId(tree);
        } catch (IllegalArgumentException ignored) {
        }
        String volume = id == null || id.indexOf(':') < 1 ? null : id.substring(0, id.indexOf(':'));
        boolean drive = "com.android.externalstorage.documents".equals(tree.getAuthority()) && volume != null && !volume.equals("primary") && !volume.equals("home");   // home: the phone's Documents
        return drive ? "That SD card or USB drive is not readable yet. Wait a moment, then pick the folder again."
                     : "That folder is not on the phone's storage (a cloud provider, say). Pick one on the phone or its SD card.";
    }
}
