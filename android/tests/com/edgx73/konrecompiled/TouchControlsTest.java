package com.edgx73.konrecompiled;

import android.content.Context;
import android.os.Looper;
import android.view.MotionEvent;

/** Uses real Android MotionEvent objects; run through app_process on a test device. */
public final class TouchControlsTest {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    private static MotionEvent event(int action, float... xy) {
        int count = xy.length / 2;
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[count];
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[count];
        for (int i = 0; i < count; i++) {
            properties[i] = new MotionEvent.PointerProperties();
            properties[i].id = i;
            properties[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
            coords[i] = new MotionEvent.PointerCoords();
            coords[i].x = xy[i * 2]; coords[i].y = xy[i * 2 + 1];
            coords[i].pressure = coords[i].size = 1;
        }
        return MotionEvent.obtain(1, 2, action, count, properties, coords,
                0, 0, 1, 1, 0, 0, 0x1002, 0);
    }

    private static void send(TouchControlsView view, int action, float... xy) {
        MotionEvent event = event(action, xy);
        try { view.onTouchEvent(event); } finally { event.recycle(); }
    }

    public static void main(String[] args) throws Exception {
        if (Looper.myLooper() == null) Looper.prepareMainLooper();
        // app_process has no Application.bindApplication. Newer Android versions
        // need a process-local shared memory instance before creating any View.
        try {
            Class<?> memory = Class.forName("com.android.internal.os.ApplicationSharedMemory");
            memory.getMethod("setInstance", memory).invoke(null, memory.getMethod("create").invoke(null));
        } catch (ClassNotFoundException ignored) {
            // Older framework.
        }
        Class<?> activityThread = Class.forName("android.app.ActivityThread");
        Object thread = activityThread.getMethod("systemMain").invoke(null);
        Context context = (Context) activityThread.getMethod("getSystemContext").invoke(thread);
        TouchControlsView view = new TouchControlsView(context);
        view.layout(0, 0, 1000, 500);
        int[] state = new int[4];
        view.setCallback((buttons, x, y, active) -> {
            state[0] = buttons; state[1] = x; state[2] = y; state[3] = active ? 1 : 0;
        });
        TouchLayout pad = new TouchLayout();
        pad.resize(1000, 500, 100, 50);
        float cx = pad.x[1], cy = pad.y[1], tx = pad.x[0], ty = pad.y[0];
        send(view, MotionEvent.ACTION_DOWN, cx, cy);
        check(state[0] == 0x2000, "circle down");
        send(view, MotionEvent.ACTION_POINTER_DOWN | (1 << 8), cx, cy, tx, ty);
        check(state[0] == 0x3000, "circle + triangle chord");
        send(view, MotionEvent.ACTION_POINTER_UP, cx, cy, tx, ty);
        check(state[0] == 0x1000 && state[3] == 1, "lift first pointer immediately");
        send(view, MotionEvent.ACTION_POINTER_UP | (1 << 8), cx, cy, tx, ty);
        check(state[0] == 0x2000, "lift second pointer immediately");
        send(view, MotionEvent.ACTION_CANCEL, cx, cy);
        check(state[0] == 0 && state[1] == 128 && state[3] == 0, "cancel neutral");
        send(view, MotionEvent.ACTION_DOWN, cx, cy);
        view.releaseAll();
        check(state[0] == 0 && state[3] == 0, "hide/focus loss releases input");
        System.out.println("PASS real MotionEvent multitouch release, cancel and focus reset");
    }
}
