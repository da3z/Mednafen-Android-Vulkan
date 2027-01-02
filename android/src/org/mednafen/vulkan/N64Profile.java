package org.mednafen.vulkan;

/** Match the supplied Windows N64 accuracy profile; input binding remains in-game. */
final class N64Profile {
    static boolean editable(String key) {
        return !key.startsWith("n64.") || key.equals("n64.xscale") ||
            key.equals("n64.yscale") || key.equals("n64.vulkan.shader");
    }
    static void apply(MednafenConfig config) {
        String[][] profile = {
            {"cpu","cached_interpreter"}, {"rdp","parallel"}, {"rsp","parallel"},
            {"vi","Filtered"}, {"dithering","1"}, {"rdp.threads","auto"},
            {"expansionpak","1"}, {"pak1","memory"}, {"pak2","memory"},
            {"pak3","memory"}, {"pak4","memory"}
        };
        for (String[] setting : profile) config.set("n64." + setting[0], setting[1]);
    }
    private N64Profile() {}
}
