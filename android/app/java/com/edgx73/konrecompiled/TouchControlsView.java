package com.edgx73.konrecompiled;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import static com.edgx73.konrecompiled.TouchLayout.*;
import android.view.MotionEvent;
import android.view.View;

/**
 * Translucent on-screen PSP pad: d-pad, face buttons, L/R and Start/Select.
 * It is hidden by GameActivity while a physical controller is connected.
 */
final class TouchControlsView extends View {
    interface Callback {
        void onState(int buttons, int x, int y, boolean active);
    }

    private static final int[] ACCENTS = {0xFF63F2C6, 0xFFFF8393, 0xFF81C6FF, 0xFFFFA6DE};
    private final TouchLayout pad = new TouchLayout();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path symbol = new Path();
    private int size = 100, height = 50;
    private int buttons;
    private int analogX = 128, analogY = 128;
    private boolean active;
    private Callback callback;

    TouchControlsView(Context context) {
        super(context);
        setFocusable(false);
        setClickable(true);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setFakeBoldText(true);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setStrokeJoin(Paint.Join.ROUND);
    }

    void setCallback(Callback value) {
        callback = value;
    }

    /** Release touches when focus is lost or a controller hides this view. */
    void releaseAll() {
        buttons = 0;
        analogX = analogY = 128;
        active = false;
        invalidate();
        if (callback != null) callback.onState(0, 128, 128, false);
    }

    void loadPreferences() {
        android.content.SharedPreferences prefs = getContext().getSharedPreferences("touch", Context.MODE_PRIVATE);
        configure(prefs.getInt("size", 100), prefs.getInt("height", 50), prefs.getInt("opacity", 85));
    }

    void configure(int size, int height, int opacity) {
        this.size = size;
        this.height = height;
        setAlpha(Math.max(35, Math.min(100, opacity)) / 100f);
        pad.resize(getWidth(), getHeight(), size, height);
        invalidate();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        pad.resize(w, h, size, height);
    }

    private void fill(int color) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(color);
    }

    private void line(int color, float width) {
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(width);
        paint.setColor(color);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float r = pad.radius;
        if (r <= 0) return;
        canvas.save();
        canvas.translate(pad.padX, pad.centerY);
        for (int i = 0; i < 4; i++) {
            boolean down = (buttons & DIRECTIONS[i]) != 0;
            float top = -pad.gap - r * .88f;
            // Each arm ends in a point, leaving the neutral centre visible.
            symbol.rewind();
            symbol.moveTo(-.70f*r, top + .25f*r);
            symbol.quadTo(-.70f*r, top, -.45f*r, top);
            symbol.lineTo(.45f*r, top);
            symbol.quadTo(.70f*r, top, .70f*r, top + .25f*r);
            symbol.lineTo(.70f*r, -.98f*r);
            symbol.lineTo(0, -.30f*r);
            symbol.lineTo(-.70f*r, -.98f*r);
            symbol.close();
            fill(down ? 0xFFFF96C6 : 0xD51B1726);
            canvas.drawPath(symbol, paint);
            line(down ? Color.WHITE : 0xACFFFFFF, r*.046f);
            canvas.drawPath(symbol, paint);
            line(down ? 0xFF36142D : Color.WHITE, r*.13f);
            float cy = -pad.gap;
            canvas.drawLine(-.29f*r, cy+.13f*r, 0, cy-.16f*r, paint);
            canvas.drawLine(0, cy-.16f*r, .29f*r, cy+.13f*r, paint);
            canvas.rotate(90);
        }
        canvas.restore();
        for (int i = 0; i < 4; i++) drawFace(canvas, i);
        pill(canvas, pad.edgeX, pad.shoulderY, L, "L");
        pill(canvas, pad.width-pad.edgeX, pad.shoulderY, TouchLayout.R, "R");
        pill(canvas, pad.edgeX, pad.systemY, SELECT, "SELECT");
        pill(canvas, pad.width-pad.edgeX, pad.systemY, START, "START");
    }

    private void drawFace(Canvas canvas, int index) {
        float x = pad.x[index], y = pad.y[index], r = pad.radius;
        int accent = ACCENTS[index];
        boolean down = (buttons & FACE[index]) != 0;
        fill(down ? accent : 0xDB171422);
        canvas.drawCircle(x, y, r, paint);
        line(down ? Color.WHITE : 0xC4FFFFFF, r * (down ? .09f : .042f));
        canvas.drawCircle(x, y, r * .98f, paint);
        line(down ? 0xFF191222 : accent, .122f*r);
        float d = r * .38f;
        switch (FACE[index]) {
        case TRIANGLE:
            symbol.rewind();
            symbol.moveTo(x, y - .51f*r);
            symbol.lineTo(x + .52f*r, y + .37f*r);
            symbol.lineTo(x - .52f*r, y + .37f*r);
            symbol.close();
            canvas.drawPath(symbol, paint);
            break;
        case CIRCLE:
            canvas.drawCircle(x, y, .46f*r, paint);
            break;
        case CROSS:
            canvas.drawLine(x-d, y-d, x+d, y+d, paint);
            canvas.drawLine(x+d, y-d, x-d, y+d, paint);
            break;
        case SQUARE:
            canvas.drawRoundRect(x-d, y-d, x+d, y+d, .05f*r, .05f*r, paint);
            break;
        }
    }

    private void pill(Canvas canvas, float x, float y, int bit, String label) {
        boolean down = (buttons & bit) != 0;
        boolean shoulder = bit == L || bit == TouchLayout.R;
        float w = pad.unit * .118f, h = pad.unit * (shoulder ? .049f : .043f);
        fill(down ? 0xFFFF96C6 : 0xCF191523);
        canvas.drawRoundRect(x-w,y-h,x+w,y+h,h,h,paint);
        line(down ? Color.WHITE : 0xB8FFFFFF, pad.unit*.0035f);
        canvas.drawRoundRect(x-w,y-h,x+w,y+h,h,h,paint);
        fill(down ? 0xFF35122C : Color.WHITE);
        paint.setTextSize(pad.unit * (shoulder ? .054f : .032f));
        canvas.drawText(label, x, y-(paint.ascent()+paint.descent())*.5f, paint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        final int action = event.getActionMasked();
        if (action != MotionEvent.ACTION_DOWN && action != MotionEvent.ACTION_MOVE
                && action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_POINTER_DOWN
                && action != MotionEvent.ACTION_POINTER_UP && action != MotionEvent.ACTION_CANCEL) {
            return super.onTouchEvent(event);
        }
        buttons = 0;
        analogX = analogY = 128;
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            releaseAll();
            return true;
        }
        // POINTER_UP still contains the lifted pointer. Reprocessing it leaves
        // its button held until another event, especially while holding chords.
        final int lifted = action == MotionEvent.ACTION_POINTER_UP ? event.getActionIndex() : -1;
        active = event.getPointerCount() > (lifted >= 0 ? 1 : 0);
        for (int i = 0; i < event.getPointerCount(); i++) {
            if (i == lifted) continue;
            float x = event.getX(i), y = event.getY(i);
            int hit = pad.hit(x, y);
            buttons |= hit;
            if ((hit & (UP | DOWN | LEFT | RIGHT)) != 0) {
                analogX = clamp(128 + Math.round((x-pad.padX) / pad.gap * 127f));
                analogY = clamp(128 + Math.round((y-pad.centerY) / pad.gap * 127f));
            }
        }
        invalidate();
        if (callback != null) callback.onState(buttons, analogX, analogY, active);
        return true;
    }

    private static int clamp(int value) {
        return Math.max(0, Math.min(255, value));
    }
}
