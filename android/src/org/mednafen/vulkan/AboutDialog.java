package org.mednafen.vulkan;

import android.app.Activity;
import android.app.AlertDialog;
import android.text.Html;
import android.text.method.LinkMovementMethod;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/** Offline license texts and upstream attribution for the Android frontend. */
final class AboutDialog {
    private AboutDialog() {}

    static void show(Activity activity, int ink) {
        TextView text = new TextView(activity);
        int pad = (int)(20 * activity.getResources().getDisplayMetrics().density);
        text.setPadding(pad, pad, pad, pad);
        text.setTextColor(ink);
        text.setTextSize(16);
        text.setText(Html.fromHtml(
            "<h2>Mednafen 1.32.1 · Android ARM64 · Vulkan</h2>" +
            "<p>Unofficial port. Not affiliated with or endorsed by the upstream developers.</p>" +
            "<p><b>Mednafen — GNU GPLv2.</b> Emulator, cores and original Mednafen icon. " +
            "<a href='https://mednafen.github.io/'>Original project</a> · " +
            "<a href='https://mednafen.github.io/releases/'>Upstream source code</a>.</p>" +
            "<p><b>Mednaffe 0.9.3 — GPL-3.0-or-later.</b> Copyright AmatCoder. " +
            "The frontend adapts the Glade layout and setting descriptions. " +
            "<a href='https://github.com/AmatCoder/mednaffe'>Original project and source code</a>.</p>" +
            "<p><b>Libretro / RetroArch common-overlays — Creative Commons Attribution 4.0 International (CC-BY-4.0).</b> " +
            "Authors: the Libretro team and individual project contributors. " +
            "<a href='https://github.com/libretro/common-overlays'>Original overlays and authors</a> · " +
            "<a href='https://creativecommons.org/licenses/by/4.0/'>License</a>. " +
            "Adaptations: Clean Outline, Flat and Named N64 converted to Android profiles; service buttons removed; PSX stick visibility toggle added.</p>" +
            "<p><b>ParaLLEl-N64</b>, commit 8fde4dac, by the Libretro, Mupen64Plus, ParaLLEl-RDP, ParaLLEl-RSP, Cxd4 and Angrylion contributors. " +
            "<a href='https://git.libretro.com/libretro/parallel-n64'>Original project and source</a>. " +
            "Component licenses include GPL-2.0-or-later, LGPL and MIT; see the bundled N64 license texts. " +
            "Native N64 module from the supplied Mednafen Vulkan source; Cached Interpreter with ParaLLEl-RSP and ParaLLEl-RDP 1× (Vulkan).</p>" +
            "<p><b>librashader 0.12.0 — MPL-2.0 OR GPL-3.0-only.</b> " +
            "<a href='https://github.com/SnowflakePowered/librashader'>Original project and source code</a>.</p>" +
            "<p>Other libraries: <a href='https://www.libsdl.org/'>SDL2</a> (zlib), " +
            "<a href='https://xiph.org/flac/'>FLAC</a> (BSD, libFLAC), " +
            "<a href='https://zlib.net/'>zlib</a> (zlib), " +
            "<a href='https://www.gnu.org/software/libiconv/'>GNU libiconv</a> (LGPL-2.1-or-later, library). " +
            "Original notices and license texts are available offline using the button below.</p>" +
            "<p>All work on this port was carried out using <b>GPT 6.3 Astra</b> and <b>GPT 6.1 Sol</b>, " +
            "as reported by the project maintainer. Upstream components retain their original authorship.</p>" +
            "<p>During a game, Back opens the menu without pausing. Configure controls invokes Alt+Shift+1. " +
            "BIOS files, games and shader packs are not included in the APK.</p>" +
            "<p><a href='https://mednafen.github.io/documentation/'>Mednafen documentation</a>.</p>",
            Html.FROM_HTML_MODE_LEGACY));
        text.setMovementMethod(LinkMovementMethod.getInstance());
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(text);
        new AlertDialog.Builder(activity).setTitle("About")
            .setView(scroll).setPositiveButton("OK", null)
            .setNeutralButton("License texts", (d, w) -> listLicenses(activity, ink)).show();
    }

    private static void listLicenses(Activity activity, int ink) {
        try {
            String[] names = activity.getAssets().list("licenses");
            if (names == null || names.length == 0) throw new java.io.IOException("License assets missing");
            Arrays.sort(names);
            new AlertDialog.Builder(activity).setTitle("Licenses")
                .setItems(names, (d, w) -> showLicense(activity, ink, names[w]))
                .setNegativeButton("Back", (d, w) -> show(activity, ink)).show();
        } catch (Exception e) { showError(activity, e); }
    }

    private static void showLicense(Activity activity, int ink, String name) {
        try (InputStream in = activity.getAssets().open("licenses/" + name)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[8192]; int size;
            while ((size = in.read(buffer)) != -1) out.write(buffer, 0, size);
            TextView text = new TextView(activity);
            text.setText(new String(out.toByteArray(), StandardCharsets.UTF_8));
            text.setTextColor(ink); text.setTextSize(14); text.setPadding(24, 16, 24, 16);
            text.setTextIsSelectable(true);
            ScrollView scroll = new ScrollView(activity); scroll.addView(text);
            new AlertDialog.Builder(activity).setTitle(name).setView(scroll)
                .setPositiveButton("Back", (d, w) -> listLicenses(activity, ink)).show();
        } catch (Exception e) { showError(activity, e); }
    }

    private static void showError(Activity activity, Exception e) {
        new AlertDialog.Builder(activity).setTitle("Licenses").setMessage(e.toString())
            .setPositiveButton("OK", null).show();
    }
}
