package com.edgx73.konrecompiled;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.os.SystemClock;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * In-game menu: frame rate, resolution, statistics, controls, bug report and
 * exit. It covers the game, which the runtime stops meanwhile, and is operated
 * by touch or entirely with a controller.
 */
final class GameMenuView extends FrameLayout {
    /** What the menu needs from the game screen. */
    interface Host {
        /** {paused, in song, network, fps, scale, scale limit}. */
        int[] state();
        void menuOpened();
        void menuClosed();
        void setVideo(int fps, int scale);
        String setting(String key);
        void saveSetting(String key, String value);
        void statsChanged();
        void editControls();
        void reportBug();
        void exitGame();
    }

    private enum Page { CLOSED, MAIN, STATS, CONTROLS, EXIT, COUNTDOWN }

    private interface Change { void run(int step); }

    private static final class Row {
        final String label;
        final String value;
        final Change action;

        Row(String label, String value, Change action) {
            this.label = label;
            this.value = value;
            this.action = action;
        }
    }

    private static final String[] POSITIONS = {"top_left", "top_right", "bottom_left", "bottom_right"};
    private static final String[] SIZES = {"small", "medium", "large"};

    private final Host host;
    private int[] fpsRates = {30, 60, 120};
    private final LinearLayout panel;
    private final TextView title;
    private final TextView note;
    private final ScrollView scroll;
    private final LinearLayout list;
    private final TextView footer;
    private final TextView countdown;
    private final List<Row> rows = new ArrayList<>();
    private final Runnable ticker = this::tick;
    private Page page = Page.CLOSED;
    private int selected;
    private int mainRow; // where the main page was left
    private int fps;
    private int scale;
    private int scaleLimit;
    private boolean network;
    private long countdownEnd;
    private int axisStep;

    GameMenuView(Context context, Host host) {
        super(context);
        this.host = host;
        setVisibility(GONE);
        setClickable(true); // touches never reach the controls underneath
        setFocusable(false);

        panel = new LinearLayout(context);
        panel.setOrientation(LinearLayout.VERTICAL);
        final GradientDrawable background = new GradientDrawable();
        background.setColor(0xF51A1526);
        background.setCornerRadius(dp(20));
        background.setStroke(Math.max(1, dp(1)), 0xFF786496);
        panel.setBackground(background);
        panel.setPadding(dp(14), dp(10), dp(14), dp(8));

        title = text(18, 0xFFFFC4E1);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        title.setPadding(dp(8), 0, dp(8), dp(4));
        panel.addView(title);

        scroll = new ScrollView(context);
        scroll.setFocusable(false);
        final LinearLayout body = new LinearLayout(context);
        body.setOrientation(LinearLayout.VERTICAL);
        note = text(13, 0xFFE1DCEB);
        note.setPadding(dp(8), 0, dp(8), dp(6));
        body.addView(note);
        list = new LinearLayout(context);
        list.setOrientation(LinearLayout.VERTICAL);
        body.addView(list);
        scroll.addView(body);
        panel.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        footer = text(11, 0xFFAFA5C3);
        footer.setGravity(Gravity.CENTER);
        footer.setPadding(0, dp(4), 0, 0);
        panel.addView(footer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        addView(panel);

        countdown = text(96, Color.WHITE);
        countdown.setTypeface(Typeface.DEFAULT_BOLD);
        countdown.setGravity(Gravity.CENTER);
        countdown.setVisibility(GONE);
        addView(countdown, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
    }

    boolean isOpen() {
        return page != Page.CLOSED;
    }

    void open() {
        if (isOpen()) return;
        final int[] state = host.state();
        network = state[2] != 0;
        fps = state[3];
        scale = state[4];
        scaleLimit = Math.max(1, state[5]);
        fpsRates = VideoAuto.fpsChoices(screenHz());
        axisStep = 0;
        host.menuOpened();
        setVisibility(VISIBLE);
        mainRow = 0;
        show(Page.MAIN);
    }

    /** Back to the game: at once, or after 3-2-1 when a song was stopped. */
    void resume() {
        if (!isOpen()) return;
        final int[] state = host.state();
        if (state[0] == 0 || state[1] == 0) {
            close();
            return;
        }
        page = Page.COUNTDOWN;
        panel.setVisibility(GONE);
        countdown.setVisibility(VISIBLE);
        setBackgroundColor(0x60100B1C);
        countdownEnd = SystemClock.uptimeMillis() + 3000;
        tick();
    }

    /** The screen went to the background: a running countdown must not end there. */
    void cancelCountdown() {
        if (page == Page.COUNTDOWN) show(Page.MAIN);
    }

    private void tick() {
        if (page != Page.COUNTDOWN) return;
        final long left = countdownEnd - SystemClock.uptimeMillis();
        if (left <= 0) {
            close();
            return;
        }
        countdown.setText(Integer.toString((int) ((left + 999) / 1000)));
        postDelayed(ticker, (left - 1) % 1000 + 1);
    }

    private void close() {
        page = Page.CLOSED;
        removeCallbacks(ticker);
        setVisibility(GONE);
        host.menuClosed();
    }

    private void show(Page next) {
        if (page == Page.MAIN && next != Page.MAIN) mainRow = selected;
        page = next;
        selected = next == Page.MAIN ? mainRow : 0;
        removeCallbacks(ticker);
        countdown.setVisibility(GONE);
        panel.setVisibility(VISIBLE);
        setBackgroundColor(0xB0100B1C);
        rebuild();
        scroll.scrollTo(0, 0);
    }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        final LayoutParams params = new LayoutParams(
                Math.min(width - dp(16), Math.max(dp(420), Math.round(width * 0.6f))),
                height - dp(20), Gravity.CENTER);
        post(() -> panel.setLayoutParams(params));
    }

    private void rebuild() {
        rows.clear();
        String heading = UiText.tr("Menú", "Menu");
        String message = "";
        switch (page) {
            case STATS:
                heading = UiText.tr("Estadísticas en pantalla", "On-screen statistics");
                stat("show_fps", "FPS");
                stat("stat_speed", UiText.tr("Velocidad del juego", "Game speed"));
                stat("stat_resolution", UiText.tr("Resolución", "Resolution"));
                stat("stat_temperature", UiText.tr("Temperatura", "Temperature"));
                stat("stat_frametime", UiText.tr("Tiempo por fotograma", "Frame time"));
                stat("stat_cpu", UiText.tr("Uso de CPU", "CPU usage"));
                stat("stat_memory", UiText.tr("Memoria", "Memory"));
                stat("stat_battery", UiText.tr("Batería", "Battery"));
                choice(UiText.tr("Posición", "Position"), "fps_position", POSITIONS, new String[]{
                        UiText.tr("Arriba izq.", "Top left"), UiText.tr("Arriba der.", "Top right"),
                        UiText.tr("Abajo izq.", "Bottom left"), UiText.tr("Abajo der.", "Bottom right")});
                choice(UiText.tr("Tamaño", "Size"), "fps_size", SIZES, new String[]{
                        UiText.tr("Pequeño", "Small"), UiText.tr("Mediano", "Medium"),
                        UiText.tr("Grande", "Large")});
                choice(UiText.tr("Fondo", "Background"), "fps_style", new String[]{"clean", "pill"},
                        new String[]{UiText.tr("No", "Off"), UiText.tr("Sí", "On")});
                rows.add(backRow());
                break;
            case CONTROLS:
                heading = UiText.tr("Controles", "Controls");
                message = getResources().getString(R.string.controls_help);
                rows.add(backRow());
                rows.add(new Row(UiText.tr("Cambiar botones y controles táctiles…",
                        "Change buttons and touch controls…"), "", step -> host.editControls()));
                break;
            case EXIT:
                heading = UiText.tr("¿Salir al lanzador?", "Exit to the launcher?");
                message = UiText.tr("Se perderá lo que no hayas guardado en el juego.",
                        "Anything you have not saved in the game will be lost.");
                rows.add(new Row(UiText.tr("Cancelar", "Cancel"), "", step -> show(Page.MAIN)));
                rows.add(new Row(UiText.tr("Salir", "Exit"), "", step -> host.exitGame()));
                break;
            default:
                if (network) {
                    message = UiText.tr("Partida en red: el juego sigue en marcha mientras el menú está abierto.",
                            "Network play: the game keeps running while this menu is open.");
                }
                rows.add(new Row(UiText.tr("Seguir jugando", "Resume"), "", step -> resume()));
                final boolean automatic = automaticQuality();
                rows.add(new Row(UiText.tr("Calidad automática", "Automatic quality"),
                        automatic ? UiText.tr("Sí", "Yes") : UiText.tr("No", "No"), step -> {
                    if (automatic) {
                        host.saveSetting(VideoAuto.VIDEO_AUTO, "0");
                    } else {
                        host.saveSetting(VideoAuto.VIDEO_AUTO, "1");
                        host.saveSetting(VideoAuto.AUTO_FPS, "0");
                        host.saveSetting(VideoAuto.AUTO_SCALE, "0");
                        final VideoAuto.Prediction predicted = prediction();
                        fps = predicted.fps;
                        scale = predicted.scale;
                        host.setVideo(predicted.fps, predicted.scale);
                    }
                }));
                rows.add(new Row(UiText.tr("Fotogramas por segundo", "Frames per second"),
                        fps + (fps == 30 ? " (original)" : ""), step -> {
                    fps = fpsRates[next(fpsRates, fps, step)];
                    host.saveSetting(VideoAuto.VIDEO_AUTO, "0");
                    host.setVideo(fps, 0);
                }));
                if (scaleLimit > 1) {
                    rows.add(new Row(UiText.tr("Resolución interna", "Internal resolution"),
                            scale + "×  " + scale * 272 + "p", step -> {
                        scale = Math.floorMod(scale - 1 + step, scaleLimit) + 1;
                        host.saveSetting(VideoAuto.VIDEO_AUTO, "0");
                        host.setVideo(0, scale);
                    }));
                }
                rows.add(new Row(UiText.tr("Estadísticas en pantalla…", "On-screen statistics…"), "",
                        step -> show(Page.STATS)));
                rows.add(new Row(UiText.tr("Controles…", "Controls…"), "", step -> show(Page.CONTROLS)));
                rows.add(new Row(UiText.tr("Reportar un fallo…", "Report a bug…"), "", step -> host.reportBug()));
                rows.add(new Row(UiText.tr("Salir al lanzador", "Exit to the launcher"), "",
                        step -> show(Page.EXIT)));
                break;
        }
        title.setText(heading);
        note.setText(message);
        note.setVisibility(message.isEmpty() ? GONE : VISIBLE);
        footer.setText(page == Page.MAIN
                ? UiText.tr("El renderizador y los idiomas se cambian en Ajustes, fuera de la partida.",
                        "The renderer and the languages are changed in Settings, outside the game.")
                : UiText.tr("A aceptar   ·   B volver", "A accept   ·   B back"));
        list.removeAllViews();
        for (int i = 0; i < rows.size(); i++) list.addView(rowView(i));
        highlight();
    }

    private Row backRow() {
        return new Row(UiText.tr("Volver", "Back"), "", step -> show(Page.MAIN));
    }

    private boolean automaticQuality() {
        return VideoAuto.isAutomatic(host.setting(VideoAuto.VIDEO_AUTO),
                host.setting(VideoAuto.LOGIC_FPS), host.setting(VideoAuto.INTERNAL_SCALE));
    }

    private int screenHz() {
        int hz = VideoDisplay.maxRefreshHz(getContext());
        if (hz <= 0) {
            hz = VideoAuto.positiveInt(host.setting(VideoAuto.SCREEN_HZ));
        }
        return hz;
    }

    private VideoAuto.Prediction prediction() {
        int height = VideoDisplay.shortSidePx(getContext());
        if (height <= 0) {
            height = VideoAuto.positiveInt(host.setting(VideoAuto.SCREEN_HEIGHT));
        }
        return VideoAuto.predict(screenHz(), height,
                VideoAuto.positiveInt(host.setting(VideoAuto.AUTO_FPS)),
                VideoAuto.positiveInt(host.setting(VideoAuto.AUTO_SCALE)),
                VideoAuto.positiveInt(host.setting(VideoAuto.AUTO_HZ)));
    }

    private void stat(String key, String label) {
        final String saved = host.setting(key);
        // The FPS counter is on unless it was turned off; the rest are off.
        final boolean on = "show_fps".equals(key) ? !"0".equals(saved) : "1".equals(saved);
        rows.add(new Row(label, on ? UiText.tr("Sí", "On") : UiText.tr("No", "Off"), step -> {
            host.saveSetting(key, on ? "0" : "1");
            host.statsChanged();
        }));
    }

    private void choice(String label, String key, String[] ids, String[] names) {
        final String saved = host.setting(key);
        int at = 0;
        for (int i = 0; i < ids.length; i++) if (ids[i].equals(saved)) at = i;
        final int current = at;
        rows.add(new Row(label, names[at], step -> {
            host.saveSetting(key, ids[Math.floorMod(current + step, ids.length)]);
            host.statsChanged();
        }));
    }

    /** Neighbour in an ascending list; a value between two steps to either of them. */
    static int next(int[] values, int current, int step) {
        int at = 0;
        for (int i = 0; i < values.length; i++) if (values[i] <= current) at = i;
        if (step < 0 && values[at] < current) return at;
        return Math.floorMod(at + step, values.length);
    }

    private View rowView(int index) {
        final Row row = rows.get(index);
        final LinearLayout line = new LinearLayout(getContext());
        line.setGravity(Gravity.CENTER_VERTICAL);
        line.setMinimumHeight(dp(44));
        line.setPadding(dp(10), dp(2), dp(4), dp(2));
        final TextView label = text(16, Color.WHITE);
        label.setText(row.label);
        line.addView(label, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        if (!row.value.isEmpty()) {
            line.addView(arrow("‹", index, -1));
            final TextView value = text(16, 0xFFFFC4E1);
            value.setText(row.value);
            value.setGravity(Gravity.CENTER);
            value.setMinWidth(dp(96));
            line.addView(value);
            line.addView(arrow("›", index, 1));
            line.setContentDescription(row.label + ": " + row.value);
        }
        line.setOnClickListener(view -> activate(index, 1));
        line.setFocusable(false); // the menu keeps its own selection
        return line;
    }

    private View arrow(String symbol, int index, int step) {
        final TextView arrow = text(24, Color.WHITE);
        arrow.setText(symbol);
        arrow.setGravity(Gravity.CENTER);
        arrow.setMinWidth(dp(44));
        arrow.setMinHeight(dp(44));
        arrow.setOnClickListener(view -> activate(index, step));
        arrow.setFocusable(false);
        return arrow;
    }

    private void activate(int index, int step) {
        if (index < 0 || index >= rows.size()) return;
        selected = index;
        final Page before = page;
        rows.get(index).action.run(step);
        // A page change has already drawn itself.
        if (page == before && !rows.get(index).value.isEmpty()) rebuild();
        else if (page == before) highlight();
    }

    private void highlight() {
        for (int i = 0; i < list.getChildCount(); i++) {
            final View line = list.getChildAt(i);
            if (i != selected) {
                line.setBackground(null);
                continue;
            }
            final GradientDrawable mark = new GradientDrawable();
            mark.setColor(0xFF880E4F);
            mark.setCornerRadius(dp(10));
            line.setBackground(mark);
            if (page != Page.CONTROLS) post(() -> line.requestRectangleOnScreen(
                    new Rect(0, 0, line.getWidth(), line.getHeight()), true));
        }
    }

    private void move(int step) {
        if (page == Page.CONTROLS) {
            // A page of text: scroll it, and choose between the buttons at its end.
            if (!scroll.canScrollVertically(step) || step < 0 && selected > 0) {
                selected = Math.max(0, Math.min(rows.size() - 1, selected + step));
                highlight();
            } else {
                scroll.smoothScrollBy(0, step * dp(72));
            }
            return;
        }
        selected = Math.floorMod(selected + step, Math.max(1, rows.size()));
        highlight();
    }

    /** Every key while the menu is open; only the volume keys pass through. */
    boolean key(KeyEvent event) {
        if (!isOpen()) return false;
        final int code = event.getKeyCode();
        if (code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN
                || code == KeyEvent.KEYCODE_VOLUME_MUTE) {
            return false;
        }
        if (event.getAction() != KeyEvent.ACTION_DOWN) return true;
        final boolean counting = page == Page.COUNTDOWN;
        final boolean first = event.getRepeatCount() == 0;
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP: if (!counting) move(-1); break;
            case KeyEvent.KEYCODE_DPAD_DOWN: if (!counting) move(1); break;
            case KeyEvent.KEYCODE_DPAD_LEFT: if (first) horizontal(-1); break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: if (first) horizontal(1); break;
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_SPACE:
            case KeyEvent.KEYCODE_NUMPAD_ENTER: case KeyEvent.KEYCODE_DPAD_CENTER:
                if (first && !counting) activate(selected, 1);
                break;
            case KeyEvent.KEYCODE_BUTTON_B: case KeyEvent.KEYCODE_BACK: case KeyEvent.KEYCODE_ESCAPE:
                if (!first) break;
                if (page == Page.MAIN) resume(); else show(Page.MAIN);
                break;
            case KeyEvent.KEYCODE_F1:
                if (first && !counting) resume();
                break;
            default:
                break;
        }
        return true;
    }

    private void horizontal(int step) {
        if (page != Page.COUNTDOWN && selected < rows.size() && !rows.get(selected).value.isEmpty()) {
            activate(selected, step);
        }
    }

    /** Stick or hat that arrives as an axis: one step per push. */
    void axes(float x, float y) {
        final int step = y < -0.6f ? 1 : y > 0.6f ? 2 : x < -0.6f ? 3 : x > 0.6f ? 4 : 0;
        if (step == 0 && (Math.abs(x) > 0.35f || Math.abs(y) > 0.35f)) return; // hysteresis
        if (step == axisStep) return;
        axisStep = step;
        if (page == Page.COUNTDOWN || page == Page.CLOSED) return;
        if (step == 1) move(-1);
        else if (step == 2) move(1);
        else if (step == 3) horizontal(-1);
        else if (step == 4) horizontal(1);
    }

    private TextView text(int sp, int color) {
        final TextView view = new TextView(getContext());
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        view.setTextColor(color);
        return view;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    /** Settings gear, drawn at the density of the screen. */
    static final class Gear extends Drawable {
        private static final int TEETH = 8;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        Gear() {
            paint.setColor(Color.WHITE);
        }

        @Override
        protected void onBoundsChange(Rect bounds) {
            final float cx = bounds.exactCenterX();
            final float cy = bounds.exactCenterY();
            final float outer = Math.min(bounds.width(), bounds.height()) / 2f;
            final float inner = outer * 0.74f;
            path.reset();
            path.setFillType(Path.FillType.EVEN_ODD);
            for (int i = 0; i < TEETH; i++) {
                final double middle = 2 * Math.PI * i / TEETH;
                final double[] angles = {middle - 0.25, middle - 0.15, middle + 0.15, middle + 0.25};
                final float[] radii = {inner, outer, outer, inner};
                for (int n = 0; n < 4; n++) {
                    final float x = cx + (float) Math.cos(angles[n]) * radii[n];
                    final float y = cy + (float) Math.sin(angles[n]) * radii[n];
                    if (i == 0 && n == 0) path.moveTo(x, y); else path.lineTo(x, y);
                }
            }
            path.close();
            path.addCircle(cx, cy, outer * 0.34f, Path.Direction.CW);
        }

        @Override public int getIntrinsicWidth() { return 96; }
        @Override public int getIntrinsicHeight() { return 96; }
        @Override public void draw(Canvas canvas) { canvas.drawPath(path, paint); }
        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter filter) { paint.setColorFilter(filter); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
