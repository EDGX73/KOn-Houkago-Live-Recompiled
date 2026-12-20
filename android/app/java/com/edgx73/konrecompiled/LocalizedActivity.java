package com.edgx73.konrecompiled;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;

import java.io.File;
import java.util.Locale;

/** Applies the interface language chosen by the player to resources and {@link UiText}. */
abstract class LocalizedActivity extends Activity {
    private String shownLanguage;

    static Context wrap(Context base) {
        final String id = UiText.load(new File(base.getFilesDir(), "root"),
                Resources.getSystem().getConfiguration().getLocales().get(0));
        final Configuration config = new Configuration(base.getResources().getConfiguration());
        config.setLocale(new Locale(id));
        return base.createConfigurationContext(config);
    }

    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(wrap(base));
        shownLanguage = UiText.language();
    }

    /**
     * The launcher screens lay themselves out when they receive the window
     * insets. Up to Android 14 the system keeps those for itself unless the
     * window asks to draw behind the bars, as later versions always do.
     */
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (this instanceof GameActivity) return; // full screen, with its own layout
        final Window window = getWindow();
        window.setStatusBarColor(Color.TRANSPARENT);
        window.setNavigationBarColor(Color.TRANSPARENT);
        final View decor = window.getDecorView();
        decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) window.setDecorFitsSystemWindows(false);
    }

    /** True when another screen changed the language since this one was built. */
    final boolean languageChanged() {
        return !UiText.language().equals(shownLanguage);
    }
}
