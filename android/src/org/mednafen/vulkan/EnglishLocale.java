package org.mednafen.vulkan;

import android.content.Context;
import android.content.res.Configuration;
import android.os.LocaleList;
import java.util.Locale;

/** Keep app-owned UI and Android widget labels in English on every device. */
final class EnglishLocale {
    private EnglishLocale() {}

    static Context wrap(Context base) {
        Locale.setDefault(Locale.ENGLISH);
        Configuration config = new Configuration(base.getResources().getConfiguration());
        config.setLocales(new LocaleList(Locale.ENGLISH));
        config.setLayoutDirection(Locale.ENGLISH);
        return base.createConfigurationContext(config);
    }
}
