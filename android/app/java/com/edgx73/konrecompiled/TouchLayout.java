package com.edgx73.konrecompiled;

/** Shared coordinates for rendering, pointer routing and the settings preview. */
final class TouchLayout {
    static final int SELECT = 1, START = 8, UP = 16, RIGHT = 32, DOWN = 64, LEFT = 128;
    static final int L = 256, R = 512, TRIANGLE = 4096, CIRCLE = 8192, CROSS = 16384, SQUARE = 32768;
    static final int[] FACE = {TRIANGLE, CIRCLE, CROSS, SQUARE};
    static final int[] DIRECTIONS = {UP, RIGHT, DOWN, LEFT};
    final float[] x = new float[4], y = new float[4];
    float unit, radius, gap, padX, centerY, faceX, width, shoulderY, systemY, edgeX;

    void resize(int w, int h, int size, int height) {
        width = w;
        unit = Math.min(h, w / 1.8f);
        float factor = Math.max(80, Math.min(115, size)) / 100f;
        radius = unit * .084f * factor;
        gap = unit * .137f * factor;
        float reach = gap + radius;
        padX = reach + unit * .032f;
        faceX = w - padX;
        edgeX = unit * .156f;
        shoulderY = h * .194f;
        systemY = h * .907f;
        float top = shoulderY + .077f * unit + reach;
        float bottom = systemY - .073f * unit - reach;
        float middle = Math.min(h * .575f, (top + bottom) * .5f + .023f * unit);
        float offset = (Math.max(0, Math.min(100, height)) - 50) / 50f;
        centerY = middle + offset * (offset < 0 ? middle - top : bottom - middle);
        for (int i = 0; i < 4; i++) {
            x[i] = faceX + (i == 1 ? gap : i == 3 ? -gap : 0);
            y[i] = centerY + (i == 2 ? gap : i == 0 ? -gap : 0);
        }
    }

    int hit(float px, float py) {
        if (unit <= 0) return 0;
        boolean left = px < width / 2;
        if (Math.abs((left ? px : width - px) - edgeX) <= .142f * unit) {
            if (Math.abs(py - shoulderY) <= .066f * unit) return left ? L : R;
            if (Math.abs(py - systemY) <= .063f * unit) return left ? SELECT : START;
        }
        float dx = px - padX, dy = py - centerY;
        float distance = (float) Math.hypot(dx, dy);
        if (distance <= gap + radius * 1.1f) {
            if (distance < radius * .44f) return 0;
            int bits = 0;
            if (Math.abs(dx) > distance * .38f) bits |= dx < 0 ? LEFT : RIGHT;
            if (Math.abs(dy) > distance * .38f) bits |= dy < 0 ? UP : DOWN;
            return bits;
        }
        // A slightly larger touch target has no order bias at the diagonal.
        float best = radius * radius * 1.32f;
        int bit = 0;
        for (int i = 0; i < 4; i++) {
            dx = px - x[i];
            dy = py - y[i];
            float d = dx * dx + dy * dy;
            if (d < best) { best = d; bit = FACE[i]; }
        }
        return bit;
    }
}
