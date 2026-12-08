package io.github.regirex.typhoon;

import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import java.io.File;
import java.io.FileDescriptor;
import org.libsdl.app.SDLActivity;

/** The game. Its log and saves are in Android/data/<the app's id>/files/, readable over USB. */
public class GameActivity extends SDLActivity {
    @Override protected void onCreate(Bundle b) {
        File out = getExternalFilesDir(null);
        try {
            new File(out, "game.log").renameTo(new File(out, "game.previous.log"));
            FileDescriptor log = Os.open(out + "/game.log", OsConstants.O_WRONLY | OsConstants.O_CREAT | OsConstants.O_TRUNC
                                                            | OsConstants.O_APPEND, 0664);
            Os.dup2(log, 1);
            Os.dup2(log, 2);
            Os.setenv("WIIKIT_PERF", "1", true);       // the speed, once a second
            for (int i = 0; i + 1 < Game.ENV.length; i += 2) Os.setenv(Game.ENV[i], Game.ENV[i + 1], true);
            if (Options.get(this, "drawing").equals("plain")) Os.setenv("WIIKIT_ES_PLAIN", "1", true);
            // a Vulkan driver of the owner's choosing (Drivers), loaded by libadrenotools in vkgl.cpp
            String[] driver = Drivers.prepare(this, Options.get(this, "driver"));
            if (driver != null) {
                Os.setenv("WIIKIT_VK_DRIVER_DIR", driver[0], true);
                Os.setenv("WIIKIT_VK_DRIVER_NAME", driver[1], true);
                Os.setenv("WIIKIT_VK_HOOK_DIR", getApplicationInfo().nativeLibraryDir, true);
            }
            // For testing over USB without a new build: env.txt next to the log, one NAME=VALUE a line
            // (e.g. WIIKIT_RENDERER=gl, WIIKIT_VK_NO_DUAL=1). Delete the file to go back to normal.
            File env = new File(out, "env.txt");
            if (env.isFile()) {
                try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader(env))) {
                    for (String line; (line = r.readLine()) != null;) {
                        int eq = line.indexOf('=');
                        if (eq > 0 && !line.startsWith("#")) Os.setenv(line.substring(0, eq).trim(), line.substring(eq + 1).trim(), true);
                    }
                } catch (java.io.IOException e) { android.util.Log.e("typhoon", "env.txt", e); }
            }
        } catch (ErrnoException e) { android.util.Log.e("typhoon", "no log file", e); }
        super.onCreate(b);
    }

    /** Held in landscape, never turned over with the device: the picture stays put while playing, and a
     *  motion control later reads the device in one known orientation. (SDL would pick sensor landscape.) */
    @Override public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override protected String[] getLibraries() { return new String[] {"SDL3", "main"}; }

    @Override protected String[] getArguments() {
        String in = getFilesDir().getPath(), out = getExternalFilesDir(null).getPath();
        return new String[] {in + "/disc", "--image", getIntent().getStringExtra("image"), "--nand", out + "/nand",
                             "--fonts", in + "/fonts", "--symbols", in + "/symbols.tsv",
                             "--shader-list", in + "/shaderlist.txt", "--settings", "--fullscreen"};
    }
}
