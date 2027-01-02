package org.mednafen.vulkan;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ApplicationInfo;
import android.content.pm.ActivityInfo;
import android.os.Build;
import android.os.Bundle;
import android.system.Os;
import android.util.Log;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import org.json.JSONArray;
import org.libsdl.app.SDLActivity;

/** Command-line SDL host. All emulator options are supplied before native startup. */
public final class MednafenActivity extends SDLActivity {
    @Override protected void attachBaseContext(Context base) {
        super.attachBaseContext(EnglishLocale.wrap(base));
    }
    private BroadcastReceiver commandReceiver;
    private String[] mednafenArguments;
    private GamepadOverlay gamepadOverlay;
    private final int[] stateSlots = new int[2]; // Save and load selections are independent.

    public static native boolean nativeCommand(String command);
    public static native String nativeGamepadInfo();
    public static native void nativeTouch(String buttons, int lx, int ly, int rx, int ry);

    @Override public void setOrientationBis(int width, int height, boolean resizable, String hint) {
        // SDL's window-size heuristics and sensor hints must not rotate a game.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override protected String[] getLibraries() {
        return new String[] { "c++_shared", "SDL2", "librashader_capi", "main" };
    }

    @Override protected String[] getArguments() {
        return mednafenArguments == null ? new String[0] : mednafenArguments;
    }

    @Override protected void onCreate(Bundle state) {
        boolean dark = getSharedPreferences("FrontendActivity", 0).getBoolean("dark", true);
        setTheme(dark ? android.R.style.Theme_Material_NoActionBar_Fullscreen : android.R.style.Theme_Material_Light_NoActionBar_Fullscreen);
        try {
            String requestedHome = getIntent().getStringExtra("home");
            File defaultHome = UserStorage.runtime(this);
            if (requestedHome == null) UserStorage.prepare();
            File home = requestedHome == null ? defaultHome : new File(requestedHome);
            if (home == null) home = getFilesDir();
            if (!home.isDirectory() && !home.mkdirs()) throw new Exception("Cannot create " + home);
            Os.setenv("MEDNAFEN_HOME", home.getAbsolutePath(), true);
            Os.setenv("HOME", home.getAbsolutePath(), true);
            Os.setenv("MEDNAFEN_NOPOPUPS", "1", true);
            String argsJson = getIntent().getStringExtra("args");
            File argumentsFile = new File(home, "arguments.json");
            if (argsJson == null && argumentsFile.isFile())
                argsJson = new String(Files.readAllBytes(argumentsFile.toPath()), StandardCharsets.UTF_8);
            JSONArray arguments = new JSONArray(argsJson == null ? "[]" : argsJson);
            boolean explicitFirmware = false;
            for (int i = 0; i < arguments.length(); i++)
                if (arguments.getString(i).equals("-filesys.path_firmware")) explicitFirmware = true;
            // Explicit CLI fixture paths remain available to automated tests.
            int extra = explicitFirmware || (requestedHome != null && !getIntent().getBooleanExtra("frontend", false)) ? 0 : 2;
            mednafenArguments = new String[arguments.length() + extra];
            if (extra != 0) {
                mednafenArguments[0] = "-filesys.path_firmware";
                mednafenArguments[1] = UserStorage.firmware().getAbsolutePath();
            }
            for (int i = 0; i < arguments.length(); i++) mednafenArguments[i + extra] = arguments.getString(i);
            Log.i("Mednafen", "Home: " + home + "; arguments: " + arguments);
        } catch (Exception e) {
            throw new IllegalArgumentException("Invalid Mednafen startup arguments", e);
        }
        android.content.SharedPreferences slots = getSharedPreferences("StateSlots", 0);
        int legacySlot = slots.getInt("slot", 0);
        for (int i = 0; i < stateSlots.length; i++) {
            int selected = slots.getInt(i == 0 ? "save" : "load", legacySlot);
            stateSlots[i] = selected >= 0 && selected <= 9 ? selected : 0;
        }
        super.onCreate(state);
        // SDL already displays the loader error; do not hide it with an overlay NPE.
        if (mBrokenLibraries) return;
        gamepadOverlay = new GamepadOverlay(this);
        mLayout.addView(gamepadOverlay, new android.view.ViewGroup.LayoutParams(-1, -1));
        // The ADB control endpoint exists only in the debuggable testing build.
        if ((getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0) {
            commandReceiver = new BroadcastReceiver() {
                @Override public void onReceive(Context context, Intent intent) {
                    String command = intent.getStringExtra("command");
                    if ("gamepad-status".equals(command)) {
                        setResultCode(1); setResultData(gamepadOverlay.status()); return;
                    }
                    if ("overlay-status".equals(command)) {
                        setResultCode(overlayDepth > 0 && mCurrentNativeState == NativeState.RESUMED ? 1 : 0);
                        setResultData("open:" + overlayDepth + ";SDL:" + mCurrentNativeState);
                        return;
                    }
                    boolean accepted = command != null && nativeCommand(command);
                    setResultCode(accepted ? 1 : 0);
                    setResultData(accepted ? "accepted" : "invalid command or SDL not ready");
                }
            };
            IntentFilter filter = new IntentFilter("org.mednafen.vulkan.COMMAND");
            if (Build.VERSION.SDK_INT >= 33)
                registerReceiver(commandReceiver, filter, Context.RECEIVER_EXPORTED);
            else registerReceiver(commandReceiver, filter);
        }
    }

    @Override public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        int key = event.getKeyCode();
        if (key == android.view.KeyEvent.KEYCODE_BACK || key == android.view.KeyEvent.KEYCODE_MENU || key == android.view.KeyEvent.KEYCODE_BUTTON_MODE) {
            if (event.getAction() == android.view.KeyEvent.ACTION_UP) onBackPressed();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private int overlayDepth;

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        // Our dialogs have their own window. Losing focus to them must never
        // send SDL's PAUSED/focus-lost events or stop audio/netplay.
        // Actual activity backgrounding still follows SDL onPause/onStop.
        if (!hasFocus && overlayDepth > 0) return;
        super.onWindowFocusChanged(hasFocus);
    }

    private void showOverlay(android.app.AlertDialog dialog) {
        if (gamepadOverlay != null) gamepadOverlay.release();
        overlayDepth++;
        dialog.setOnDismissListener(d -> { overlayDepth--; Log.i("Mednafen", "Overlay dismissed"); });
        dialog.show();
        Log.i("Mednafen", "Overlay opened without SDL pause");
    }

    @Override public void onBackPressed() {
        if (overlayDepth > 0) return;
        android.widget.LinearLayout content = new android.widget.LinearLayout(this);
        content.setOrientation(android.widget.LinearLayout.VERTICAL);
        int pad = (int)(16 * getResources().getDisplayMetrics().density);
        content.setPadding(pad, 0, pad, pad);
        android.widget.CheckBox enabled = new android.widget.CheckBox(this);
        enabled.setText("On-screen gamepad (" + gamepadOverlay.coreName() + ")");
        enabled.setChecked(gamepadOverlay.enabled());
        enabled.setEnabled(gamepadOverlay.supported());
        content.addView(enabled);
        android.widget.TextView visibility = new android.widget.TextView(this);
        visibility.setText("Opacity: " + gamepadOverlay.opacity() + "%");
        content.addView(visibility);
        android.widget.SeekBar opacity = new android.widget.SeekBar(this);
        opacity.setMax(100); opacity.setProgress(gamepadOverlay.opacity());
        opacity.setEnabled(gamepadOverlay.supported()); content.addView(opacity);
        enabled.setOnCheckedChangeListener((button, value) -> gamepadOverlay.setOverlayEnabled(value));
        opacity.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(android.widget.SeekBar bar, int value, boolean fromUser) {
                if (fromUser) gamepadOverlay.setOpacity(value);
                visibility.setText("Opacity: " + value + "%");
            }
            public void onStartTrackingTouch(android.widget.SeekBar bar) {}
            public void onStopTrackingTouch(android.widget.SeekBar bar) {}
        });
        if (gamepadOverlay.coreName().equals("psx")) {
            android.widget.TextView hint = new android.widget.TextView(this);
            hint.setText("Both analog sticks work with DualShock. With a digital controller, the left stick acts as the D-pad.");
            content.addView(hint);
        }
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(content);
        android.app.AlertDialog menu = new android.app.AlertDialog.Builder(this).setTitle("Mednafen").setView(scroll).create();
        String[] labels = {"Resume", "Save state (F5)", "Load state (F7)", "Reset (F10)", "Netplay console", "Configure controls", "End game"};
        for (int i = 0; i < labels.length; i++) {
            final int which = i;
            if (which == 1 || which == 2) {
                addStateAction(content, menu, labels[i], which == 1 ? 62 : 64, which - 1);
                continue;
            }
            android.widget.Button button = new android.widget.Button(this);
            button.setText(labels[i]); content.addView(button);
            button.setOnClickListener(v -> {
                menu.dismiss();
                if (which == 3) press(67);
                if (which == 4) {
                    android.widget.EditText input = new android.widget.EditText(this);
                    input.setSingleLine(); input.setHint("/connect, /quit or a message");
                    showOverlay(new android.app.AlertDialog.Builder(this).setTitle("Netplay")
                        .setView(input).setPositiveButton("Send", (d,w) -> nativeCommand("net " + input.getText().toString()))
                        .setNegativeButton("Cancel", null).create());
                }
                if (which == 5) configureControls();
                if (which == 6) nativeCommand("quit");
            });
        }
        showOverlay(menu);
    }

    private void addStateAction(android.widget.LinearLayout content, android.app.AlertDialog menu,
                                String label, int action, int slotIndex) {
        String slotKey = slotIndex == 0 ? "save" : "load";
        String slotDescription = slotIndex == 0 ? "Save state slot " : "Load state slot ";
        android.widget.LinearLayout row = new android.widget.LinearLayout(this);
        row.setWeightSum(10);
        android.widget.Button button = new android.widget.Button(this);
        button.setText(label);
        button.setMinWidth(0); button.setMinimumWidth(0);
        row.addView(button, new android.widget.LinearLayout.LayoutParams(0, -2, 7));
        android.widget.Button slot = new android.widget.Button(this);
        slot.setMinWidth(0); slot.setMinimumWidth(0);
        slot.setText(Integer.toString(stateSlots[slotIndex]));
        slot.setContentDescription(slotDescription + stateSlots[slotIndex] + ". Tap for next slot");
        row.addView(slot, new android.widget.LinearLayout.LayoutParams(0, -2, 3));
        content.addView(row, new android.widget.LinearLayout.LayoutParams(-1, -2));
        slot.setOnClickListener(v -> {
            stateSlots[slotIndex] = (stateSlots[slotIndex] + 1) % 10;
            getSharedPreferences("StateSlots", 0).edit().putInt(slotKey, stateSlots[slotIndex]).apply();
            slot.setText(Integer.toString(stateSlots[slotIndex]));
            slot.setContentDescription(slotDescription + stateSlots[slotIndex] + ". Tap for next slot");
        });
        button.setOnClickListener(v -> {
            menu.dismiss();
            // Select the persisted slot before the action, even if a keyboard
            // changed Mednafen's current slot since the menu was last opened.
            int selected = stateSlots[slotIndex];
            press(selected == 0 ? 39 : 29 + selected);
            new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> press(action), 220);
        });
    }

    @Override protected void onPause() {
        if (gamepadOverlay != null) gamepadOverlay.release();
        super.onPause();
    }

    private void configureControls() {
        android.os.Handler handler = new android.os.Handler(android.os.Looper.getMainLooper());
        // Restore the SDL window before injecting Alt+Shift+1 (virtual port 1).
        handler.postDelayed(() -> {
            nativeCommand("key 226 1"); // Left Alt
            nativeCommand("key 225 1"); // Left Shift
            nativeCommand("key 30 1");  // 1
            // Also works with Mednafen's standard dangerous-command hold delay.
            handler.postDelayed(() -> {
                nativeCommand("key 30 0");
                nativeCommand("key 225 0");
                nativeCommand("key 226 0");
            }, 1200);
        }, 150);
    }

    private void press(int scancode) {
        nativeCommand("key " + scancode + " 1");
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> nativeCommand("key " + scancode + " 0"), 120);
    }

    @Override protected void onDestroy() {
        if (gamepadOverlay != null) gamepadOverlay.stop();
        if (commandReceiver != null) {
            unregisterReceiver(commandReceiver);
            commandReceiver = null;
        }
        super.onDestroy();
        // SDL and the emulator have process-global state. The launcher lives in
        // :frontend so ending this process makes the next game a clean startup.
        if (getIntent().getBooleanExtra("frontend", false)) {
            Intent launcher = new Intent(this, FrontendActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            android.app.ActivityOptions options = android.app.ActivityOptions.makeBasic(); options.setLaunchDisplayId(0);
            startActivity(launcher, options.toBundle());
        }
        android.os.Process.killProcess(android.os.Process.myPid());
    }
}
