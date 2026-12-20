package com.edgx73.konrecompiled;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.PowerManager;
import android.os.Process;
import android.os.SystemClock;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.util.Locale;

/**
 * Text of the on-screen statistics. Everything comes from the runtime or from
 * system calls that need no permission; a value that cannot be read is shown as
 * not available.
 */
final class StatsOverlay {
    private final Context context;
    private boolean fps = true;
    private boolean speed, resolution, temperature, frameTime, cpu, memory, battery;
    private long cpuTime = -1;
    private long wallTime;

    StatsOverlay(Context context) {
        this.context = context;
    }

    void load(File root) {
        fps = !"0".equals(GameSettings.get(root, "show_fps"));
        speed = on(root, "stat_speed");
        resolution = on(root, "stat_resolution");
        temperature = on(root, "stat_temperature");
        frameTime = on(root, "stat_frametime");
        cpu = on(root, "stat_cpu");
        memory = on(root, "stat_memory");
        battery = on(root, "stat_battery");
        cpuTime = -1;
    }

    private static boolean on(File root, String key) {
        return "1".equals(GameSettings.get(root, key));
    }

    boolean any() {
        return fps || speed || resolution || temperature || frameTime || cpu || memory || battery;
    }

    /** One line per statistic. {@code values}: speed %, frame ms, worst ms, width, height. */
    String text(double rate, double[] values) {
        final double[] measured = values != null && values.length >= 5 ? values : new double[5];
        final StringBuilder out = new StringBuilder();
        if (fps) add(out, rate > 0 ? format("%.1f FPS", rate) : "FPS " + none());
        if (speed) {
            add(out, UiText.tr("Velocidad ", "Speed ")
                    + (measured[0] > 0 ? format("%.0f %%", measured[0]) : none()));
        }
        if (resolution) {
            add(out, measured[3] > 0 && measured[4] > 0
                    ? format("%.0f×%.0f", measured[3], measured[4]) : none());
        }
        if (frameTime) {
            add(out, measured[1] > 0
                    ? format(UiText.tr("%.1f ms (máx. %.1f)", "%.1f ms (max %.1f)"),
                            measured[1], measured[2])
                    : none());
        }
        if (temperature || battery) {
            // Sticky broadcast: a read, nothing stays registered.
            final Intent state = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if (temperature) add(out, temperatureText(state));
            if (battery) add(out, UiText.tr("Batería ", "Battery ") + batteryText(state));
        }
        if (cpu) cpuLine(out);
        if (memory) add(out, "RAM " + memoryText());
        return out.toString();
    }

    private String temperatureText(Intent state) {
        final int tenths = state == null ? 0 : state.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0);
        String out = UiText.tr("Temp. batería ", "Battery temp. ")
                + (tenths <= 0 || tenths > 1500 ? none() : format("%.1f °C", tenths / 10.0));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            final PowerManager power = (PowerManager) context.getSystemService(Context.POWER_SERVICE);
            final int level = power == null ? 0 : power.getCurrentThermalStatus();
            if (level >= PowerManager.THERMAL_STATUS_SEVERE) out += UiText.tr(" · muy caliente", " · very hot");
            else if (level == PowerManager.THERMAL_STATUS_MODERATE) out += UiText.tr(" · caliente", " · hot");
            else if (level == PowerManager.THERMAL_STATUS_LIGHT) out += UiText.tr(" · templado", " · warm");
        }
        return out;
    }

    private static String batteryText(Intent state) {
        if (state == null) return none();
        final int level = state.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
        final int full = state.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
        return level < 0 || full <= 0 ? none() : Math.round(level * 100f / full) + " %";
    }

    /** Share of the whole processor used by the app since the last line. */
    private void cpuLine(StringBuilder out) {
        final long used = Process.getElapsedCpuTime();
        final long now = SystemClock.elapsedRealtime();
        if (cpuTime >= 0 && now > wallTime) {
            final double share = (used - cpuTime) * 100.0 / (now - wallTime)
                    / Math.max(1, Runtime.getRuntime().availableProcessors());
            add(out, "CPU " + format("%.0f %%", Math.min(100, share)));
        } else {
            add(out, "CPU " + none());
        }
        cpuTime = used;
        wallTime = now;
    }

    private static String memoryText() {
        try (BufferedReader reader = new BufferedReader(new FileReader("/proc/self/status"))) {
            for (String line; (line = reader.readLine()) != null; ) {
                if (line.startsWith("VmRSS:")) {
                    return Long.parseLong(line.replaceAll("[^0-9]", "")) / 1024 + " MB";
                }
            }
        } catch (IOException | NumberFormatException ignored) {
            // Shown as not available.
        }
        return none();
    }

    private static String none() {
        return UiText.tr("no disponible", "n/a");
    }

    private static String format(String pattern, Object... values) {
        return String.format(Locale.ROOT, pattern, values);
    }

    private static void add(StringBuilder out, String line) {
        if (out.length() > 0) out.append('\n');
        out.append(line);
    }
}
