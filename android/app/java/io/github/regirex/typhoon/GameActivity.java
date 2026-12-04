package io.github.regirex.typhoon;

import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import java.io.File;
import java.io.FileDescriptor;
import org.libsdl.app.SDLActivity;

/** The game. Its log and saves are in Android/data/io.github.regirex.typhoon/files/, readable over USB. */
public class GameActivity extends SDLActivity {
    @Override protected void onCreate(Bundle b) {
        File out = getExternalFilesDir(null);
        try {
            new File(out, "game.log").renameTo(new File(out, "game.previous.log"));
            FileDescriptor log = Os.open(out + "/game.log", OsConstants.O_WRONLY | OsConstants.O_CREAT | OsConstants.O_TRUNC
                                                            | OsConstants.O_APPEND, 0600);
            Os.dup2(log, 1);
            Os.dup2(log, 2);
            Os.setenv("WIIKIT_PERF", "1", true);       // the speed, once a second
            Os.setenv("TLS_HITCH", "1", true);         // frames later than 50 ms
            if (Options.get(this, "drawing").equals("plain")) Os.setenv("WIIKIT_ES_PLAIN", "1", true);
        } catch (ErrnoException e) { android.util.Log.e("typhoon", "no log file", e); }
        super.onCreate(b);
    }

    @Override protected String[] getLibraries() { return new String[] {"SDL3", "main"}; }

    @Override protected String[] getArguments() {
        String in = getFilesDir().getPath(), out = getExternalFilesDir(null).getPath();
        return new String[] {in + "/disc", "--image", getIntent().getStringExtra("image"), "--nand", out + "/nand",
                             "--fonts", in + "/fonts", "--symbols", in + "/symbols.tsv",
                             "--shader-list", in + "/shaderlist.txt", "--settings", "--fullscreen"};
    }
}
