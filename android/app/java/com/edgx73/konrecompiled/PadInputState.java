package com.edgx73.konrecompiled;

import java.util.HashMap;
import java.util.Map;

/** One physical controller's state; independent of Android for regression tests. */
final class PadInputState {
    private final Map<Integer, Integer> keys = new HashMap<>();
    private float axisX, axisY, hatX, hatY;
    private int sentButtons = -1, sentX, sentY;
    private boolean sentController;

    // Compare the values the game actually sees, after dead zone and rounding.
    // Repeated Android key-downs and stick jitter need no additional JNI call.
    boolean changed(int buttons, int x, int y, boolean controller) {
        if (buttons == sentButtons && x == sentX && y == sentY && controller == sentController) {
            return false;
        }
        sentButtons = buttons;
        sentX = x;
        sentY = y;
        sentController = controller;
        return true;
    }

    void key(int key, int button, boolean down) {
        if (down) keys.put(key, button); else keys.remove(key);
    }

    void motion(float x, float y, float hx, float hy) {
        axisX = x; axisY = y; hatX = hx; hatY = hy;
    }

    int buttons() {
        int buttons = 0;
        for (int bit : keys.values()) buttons |= bit;
        if (hatY < -0.5f) buttons |= 0x10;
        if (hatX > 0.5f) buttons |= 0x20;
        if (hatY > 0.5f) buttons |= 0x40;
        if (hatX < -0.5f) buttons |= 0x80;
        return buttons;
    }

    int x() { return axis(axisX); }
    int y() { return axis(axisY); }

    private static int axis(float value) {
        if (!Float.isFinite(value) || Math.abs(value) < 0.18f) return 128;
        return Math.max(0, Math.min(255,
                Math.round(128f + Math.max(-1f, Math.min(1f, value)) * 127f)));
    }
}
