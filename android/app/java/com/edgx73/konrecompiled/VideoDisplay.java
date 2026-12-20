package com.edgx73.konrecompiled;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.graphics.Point;
import android.os.Build;
import android.provider.Settings;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.WindowManager;

/**
 * Android side of the automatic video detection: reads the physical screen
 * size, the maximum refresh rate at the current resolution and the system's
 * peak_refresh_rate limit (no permission needed). All decisions stay in
 * {@link VideoAuto} so they can be tested on the host.
 */
final class VideoDisplay {
    private VideoDisplay() {
    }

    static Display display(Context context) {
        if (context == null) {
            return null;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && context instanceof Activity) {
            final Display current = ((Activity) context).getDisplay();
            if (current != null) {
                return current;
            }
        }
        final WindowManager manager = (WindowManager) context.getSystemService(Context.WINDOW_SERVICE);
        return manager == null ? null : manager.getDefaultDisplay();
    }

    /** Rounded max refresh rate of the supported modes at the current resolution, or 0. */
    static int maxRefreshHz(Context context) {
        final Display display = display(context);
        if (display == null) {
            return 0;
        }
        try {
            final Display.Mode current = display.getMode();
            final Display.Mode[] modes = display.getSupportedModes();
            if (current == null || modes == null || modes.length == 0) {
                return 0;
            }
            final int[] widths = new int[modes.length];
            final int[] heights = new int[modes.length];
            final float[] rates = new float[modes.length];
            for (int i = 0; i < modes.length; i++) {
                widths[i] = modes[i].getPhysicalWidth();
                heights[i] = modes[i].getPhysicalHeight();
                rates[i] = modes[i].getRefreshRate();
            }
            return VideoAuto.maxRefreshRateForCurrent(
                    current.getPhysicalWidth(), current.getPhysicalHeight(),
                    widths, heights, rates);
        } catch (RuntimeException error) {
            return 0;
        }
    }

    /** Physical screen short side in pixels, or 0 when it cannot be read. */
    static int shortSidePx(Context context) {
        final Display display = display(context);
        if (display != null) {
            try {
                final Point size = new Point();
                display.getRealSize(size);
                final int shortSide = Math.min(size.x, size.y);
                if (shortSide > 0) {
                    return shortSide;
                }
            } catch (RuntimeException ignored) {
            }
        }
        if (context != null) {
            final DisplayMetrics metrics = context.getResources().getDisplayMetrics();
            final int shortSide = Math.min(metrics.widthPixels, metrics.heightPixels);
            if (shortSide > 0) {
                return shortSide;
            }
        }
        return 0;
    }

    /** Settings.System peak_refresh_rate (read-only), or NaN when absent/unusable. */
    static double peakRefreshLimit(ContentResolver resolver) {
        if (resolver == null) {
            return Double.NaN;
        }
        try {
            final String raw = Settings.System.getString(resolver, VideoAuto.PEAK_REFRESH_RATE);
            return VideoAuto.parsePeakRefreshRate(raw);
        } catch (RuntimeException error) {
            return Double.NaN;
        }
    }
}
