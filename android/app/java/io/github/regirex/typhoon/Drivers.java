package io.github.regirex.typhoon;

import android.content.Context;
import android.os.Environment;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Vulkan drivers other than the device's own, for this app only (libadrenotools, in vkgl.cpp).
 * The owner puts a driver's .zip (as made for AdrenoTools, e.g. Mesa's Turnip: a .so and a
 * meta.json) in Typhoon/drivers on the device's storage; all the Typhoon games share that folder.
 * A chosen one is unpacked into the app's own storage, where Android lets it be loaded.
 */
final class Drivers {
    static final String SYSTEM = "system";

    static File folder() { return new File(Environment.getExternalStorageDirectory(), "Typhoon/drivers"); }

    /** The .zip files in the folder, by name; the folder is made if it is not there. */
    static List<String> list() {
        File d = folder();
        d.mkdirs();
        List<String> names = new ArrayList<>();
        File[] all = d.listFiles();
        if (all != null)
            for (File f : all)
                if (f.isFile() && f.getName().toLowerCase().endsWith(".zip")) names.add(f.getName());
        java.util.Collections.sort(names);
        return names;
    }

    /** The setting's row: the device's own driver first, then each .zip. */
    static String[] option() {
        List<String> o = new ArrayList<>();
        o.add("driver");
        o.add("Vulkan driver");
        o.add(SYSTEM);
        o.add("The device's own");
        for (String n : list()) { o.add(n); o.add(n.substring(0, n.length() - 4)); }
        return o.toArray(new String[0]);
    }

    /**
     * The chosen driver, unpacked if it is not yet (or the .zip changed): {folder ending in /, library name},
     * or null for the device's own or when it cannot be had.
     */
    static String[] prepare(Context c, String zipName) {
        if (zipName == null || zipName.equals(SYSTEM)) return null;
        File zip = new File(folder(), zipName);
        if (!zip.isFile()) return null;
        File dir = new File(c.getFilesDir(), "drivers/" + zipName.substring(0, zipName.length() - 4));
        File stamp = new File(dir, ".from");
        String want = zip.length() + " " + zip.lastModified();
        try {
            if (!stamp.isFile() || !new String(Files.readAllBytes(stamp.toPath()), StandardCharsets.UTF_8).equals(want)) {
                delete(dir);
                dir.mkdirs();
                try (ZipInputStream in = new ZipInputStream(new java.io.FileInputStream(zip))) {
                    for (ZipEntry e; (e = in.getNextEntry()) != null; ) {
                        if (e.isDirectory()) continue;
                        String name = new File(e.getName()).getName();         // flat, and nothing outside the folder
                        if (name.isEmpty() || name.startsWith(".")) continue;
                        try (OutputStream out = new FileOutputStream(new File(dir, name))) { copy(in, out); }
                    }
                }
                Files.write(stamp.toPath(), want.getBytes(StandardCharsets.UTF_8));
            }
            String lib = null;
            File meta = new File(dir, "meta.json");
            if (meta.isFile()) {
                Matcher m = Pattern.compile("\"libraryName\"\\s*:\\s*\"([^\"]+)\"")
                                   .matcher(new String(Files.readAllBytes(meta.toPath()), StandardCharsets.UTF_8));
                if (m.find()) lib = m.group(1);
            }
            if (lib == null) {
                File[] all = dir.listFiles();
                if (all != null) for (File f : all) if (f.getName().endsWith(".so")) { lib = f.getName(); break; }
            }
            if (lib == null || !new File(dir, lib).isFile()) return null;
            return new String[] {dir.getPath() + "/", lib};
        } catch (IOException e) {
            android.util.Log.e("typhoon", "driver " + zipName, e);
            return null;
        }
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[1 << 16];
        for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
    }

    private static void delete(File f) {
        File[] all = f.listFiles();
        if (all != null) for (File g : all) delete(g);
        f.delete();
    }
}
