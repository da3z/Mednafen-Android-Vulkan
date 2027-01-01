package org.mednafen.vulkan;

import android.content.Context;
import android.os.Environment;
import java.io.*;

/** Shared, user-visible directory. Never ships or downloads firmware. */
final class UserStorage {
    static File root() { return new File(Environment.getExternalStorageDirectory(), "Mednafen"); }
    static File runtime(Context context) { return new File(context.getFilesDir(), "frontend-runtime"); }
    static File firmware() { return new File(root(), "firmware"); }
    static File shaders() { return new File(root(), "shaders"); }
    static boolean allowed() { return android.os.Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager(); }
    static void prepare() throws IOException {
        for (File f : new File[]{root(), firmware(), new File(root(), "roms"), shaders()})
            if (!f.isDirectory() && !f.mkdirs()) throw new IOException("Cannot create " + f);
        File readme = new File(firmware(), "README.txt");
        if (!readme.exists()) try (Writer w = new OutputStreamWriter(new FileOutputStream(readme), "UTF-8")) {
            w.write("Place your own legally obtained Mednafen BIOS/firmware files here.\nNo BIOS files are distributed with this application.\nSee https://mednafen.github.io/documentation/ for required filenames.\n");
        }
        File shaderHelp = new File(shaders(), "README.txt");
        if (!shaderHelp.exists()) try (Writer w = new OutputStreamWriter(new FileOutputStream(shaderHelp), "UTF-8")) {
            w.write("Place RetroArch Slang presets (.slangp) here with their .slang files, includes and LUT images.\nPreserve relative subdirectories, e.g. copy the shaders_slang collection contents here.\nSelect a preset in Systems before starting a game. Changes during gameplay are disabled.\nNo shader collection is bundled with the APK.\n");
        }
    }
}
