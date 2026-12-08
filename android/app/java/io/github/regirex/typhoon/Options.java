package io.github.regirex.typhoon;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.LinkedHashMap;
import java.util.Map;

/** The settings, kept as "key = value" lines in the file the game itself reads (the runtime's menu.h). */
final class Options {
    /** The game's own list (android/games/<game>/Game.java). */
    static final String[][] ALL = Game.OPTIONS;

    private static File file(Context c) { return new File(c.getFilesDir(), "settings.txt"); }

    static Map<String, String> load(Context c) {
        Map<String, String> m = new LinkedHashMap<>();
        for (String[] o : ALL) m.put(o[0], o[2]);
        m.put("screen", "full");
        m.put("driver", Drivers.SYSTEM);                       // its choices are the files found (Drivers)
        try {
            for (String line : Files.readAllLines(file(c).toPath(), StandardCharsets.UTF_8)) {
                String[] kv = line.split(" = ", 2);
                if (kv.length == 2 && m.containsKey(kv[0])) m.put(kv[0], kv[1].trim());
            }
        } catch (IOException e) { /* no file yet: the defaults */ }
        return m;
    }

    static void save(Context c, Map<String, String> m) {
        StringBuilder s = new StringBuilder();
        for (Map.Entry<String, String> e : m.entrySet()) s.append(e.getKey()).append(" = ").append(e.getValue()).append("\n");
        try { Files.write(file(c).toPath(), s.toString().getBytes(StandardCharsets.UTF_8)); }
        catch (IOException e) { android.util.Log.e("typhoon", "settings not saved", e); }
    }

    static String get(Context c, String key) { return load(c).get(key); }
}
