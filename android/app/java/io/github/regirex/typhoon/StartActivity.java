package io.github.regirex.typhoon;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;

/** Asks for file access, finds the disc image, unpacks the small files, then starts the game. */
public class StartActivity extends Activity {
    private TextView text;
    private Button button;
    private LinearLayout rows;
    private boolean busy;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        // the logs readable over USB (adb), also the ones an earlier version wrote for itself only
        File out = getExternalFilesDir(null);
        for (String n : new String[] {"game.log", "game.previous.log"}) new File(out, n).setReadable(true, false);
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        l.setPadding(48, 24, 48, 24);
        text = new TextView(this);
        text.setTextSize(18);
        text.setGravity(Gravity.CENTER);
        button = new Button(this);
        l.addView(text);
        l.addView(button, new LinearLayout.LayoutParams(-2, -2));
        rows = new LinearLayout(this);
        rows.setOrientation(LinearLayout.VERTICAL);
        l.addView(rows, new LinearLayout.LayoutParams(900, -2));
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(l);
        setContentView(scroll);
    }

    @Override protected void onResume() {
        super.onResume();
        if (busy) return;
        if (!Environment.isExternalStorageManager()) {
            show("The game is read from your own disc image (.wbfs).\nAndroid has to allow this app to open it.", "Allow", () ->
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                         Uri.parse("package:" + getPackageName()))));
            return;
        }
        search();
    }

    /** One row a setting: a button that steps through its choices. Works by touch and with the pad. */
    private void settings(String image) {
        final java.util.Map<String, String> values = Options.load(this);
        show(Game.NAME, "Play", () -> {
            Options.save(this, values);
            startActivity(new Intent(this, GameActivity.class).putExtra("image", image));
            finish();
        });
        rows.removeAllViews();
        java.util.List<String[]> all = new java.util.ArrayList<>(java.util.Arrays.asList(Options.ALL));
        if (Game.VULKAN) all.add(1, Drivers.option());            // after Graphics
        for (String[] o : all) {
            Button b = new Button(this);
            b.setAllCaps(false);
            Runnable label = () -> {
                for (int i = 2; i < o.length; i += 2)
                    if (o[i].equals(values.get(o[0]))) { b.setText(o[1] + ":  " + o[i + 1]); return; }
                values.put(o[0], o[2]);
                b.setText(o[1] + ":  " + o[3]);
            };
            label.run();
            b.setOnClickListener(v -> {
                int at = 2;
                for (int i = 2; i < o.length; i += 2) if (o[i].equals(values.get(o[0]))) at = i;
                values.put(o[0], o[at + 2 < o.length ? at + 2 : 2]);
                label.run();
            });
            rows.addView(b, new LinearLayout.LayoutParams(-1, -2));
        }
        button.requestFocus();
    }

    private void show(String s, String label, Runnable r) {
        text.setText(s);
        button.setVisibility(r == null ? android.view.View.GONE : android.view.View.VISIBLE);
        button.setText(label);
        button.setOnClickListener(v -> r.run());
    }

    private void search() {
        busy = true;
        show("Looking for the disc image...", "", null);
        new Thread(() -> {
            String found = null, problem = null;
            try {
                unpack("game", getFilesDir());
                String last = getPreferences(MODE_PRIVATE).getString("image", "");
                if (isGame(new File(last))) found = last;
                for (StorageVolume v : getSystemService(StorageManager.class).getStorageVolumes())
                    if (found == null && v.getDirectory() != null) found = find(v.getDirectory(), 5);
            } catch (IOException e) { problem = e.toString(); }
            final String image = found, error = problem;
            runOnUiThread(() -> {
                busy = false;
                if (isFinishing() || isDestroyed()) return;
                if (image == null) {
                    show(error != null ? "Could not prepare the game: " + error
                         : "No disc image of " + Game.NAME + " (North America) found.\nPut the .wbfs file on this device or its SD card.",
                         "Look again", this::search);
                    return;
                }
                getPreferences(MODE_PRIVATE).edit().putString("image", image).apply();
                settings(image);
            });
        }).start();
    }

    /** A WBFS file holds a copy of the disc's header, game ID first, at 0x200. */
    private static boolean isGame(File f) {
        if (!f.getName().toLowerCase().endsWith(".wbfs")) return false;
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
            byte[] id = new byte[6];
            r.seek(0x200);
            r.readFully(id);
            return new String(id, "US-ASCII").equals(Game.DISC_ID);
        } catch (IOException e) { return false; }
    }

    private static String find(File dir, int depth) {
        File[] all = dir.listFiles();
        if (all == null) return null;
        for (File f : all) if (f.isFile() && isGame(f)) return f.getPath();
        if (depth > 0)
            for (File f : all)
                if (f.isDirectory() && !f.getName().equals("Android") && !f.getName().startsWith(".")) {
                    String s = find(f, depth - 1);
                    if (s != null) return s;
                }
        return null;
    }

    private void unpack(String asset, File to) throws IOException {
        String[] inside = getAssets().list(asset);
        if (inside != null && inside.length > 0) {
            to.mkdirs();
            for (String n : inside) unpack(asset + "/" + n, new File(to, n));
            return;
        }
        try (InputStream in = getAssets().open(asset); OutputStream out = new FileOutputStream(to)) {
            byte[] buf = new byte[1 << 16];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
        }
    }
}
