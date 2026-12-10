package com.nsd3recomp.game;

import android.os.Build;
import android.os.Bundle;
import android.os.PowerManager;
import android.system.Os;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;

import org.libsdl.app.SDLActivity;

// SDL's activity, running the game (libmain.so's SDL_main) full screen, in landscape, with the
// screen kept on. Settings come from d3.cfg in the app's external files folder (docs/ANDROID.md).
public class D3Activity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL2", "main"};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        setFolders();
        super.onCreate(savedInstanceState);   // loads libmain.so
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            getWindow().getAttributes().layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        hideSystemBars();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemBars();
        }
    }

    // The game's folders, and d3.cfg's settings, in the environment before libmain.so is loaded:
    // the game's static initialisers already read the mods' settings (mods.txt in the save
    // folder; the Season setting is one), before SDL_main and src/host/android.cpp run.
    private void setFolders() {
        File files = getExternalFilesDir(null);
        if (files == null) {
            files = getFilesDir();
        }
        String base = files.getAbsolutePath();
        try {
            File cfg = new File(files, "d3.cfg");
            if (cfg.isFile()) {
                try (BufferedReader in = new BufferedReader(new FileReader(cfg))) {
                    String line;
                    while ((line = in.readLine()) != null) {
                        line = line.trim();
                        if (line.startsWith("#")) {
                            continue;   // as src/host/android.cpp reads it
                        }
                        int eq = line.indexOf('=');
                        String key = eq > 0 ? line.substring(0, eq).trim() : "";
                        if (key.startsWith("D3_") || key.equals("SDL_GAMECONTROLLERCONFIG")) {
                            Os.setenv(key, line.substring(eq + 1).trim(), true);
                        }
                    }
                }
            }
            Os.setenv("D3_GAME_DIR", base + "/game", false);
            Os.setenv("D3_SAVE_DIR", base + "/save", false);
            Os.setenv("D3_SHADER_CACHE", base + "/shaders", false);
            new File(Os.getenv("D3_SAVE_DIR")).mkdirs();
        } catch (Exception e) {
            Log.w("NSD3Recomp", "could not set the game's folders: " + e);
        }
    }

    // Android's low-memory warnings and the phone's heat, for the log (src/host/android.cpp
    // asks for them every 2 s from a thread of its own).
    private static volatile int sTrimLevel = 0;

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        sTrimLevel = Math.max(sTrimLevel, level);
    }

    @Override
    public void onLowMemory() {
        super.onLowMemory();
        sTrimLevel = 1000;
    }

    // The highest warning since the last call, then none (0).
    public int takeTrimLevel() {
        int level = sTrimLevel;
        sTrimLevel = 0;
        return level;
    }

    // PowerManager's THERMAL_STATUS_* (0 none to 6 shutdown), or -1 before Android 10.
    public int heatStatus() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return -1;
        }
        PowerManager power = (PowerManager) getSystemService(POWER_SERVICE);
        return power != null ? power.getCurrentThermalStatus() : -1;
    }

    private void hideSystemBars() {
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }
}
