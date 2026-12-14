package com.edgx73.konrecompiled;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.res.Configuration;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.text.InputFilter;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

/**
 * Fullscreen game window.
 *
 * <p>The native runtime renders the 480x272 PSP frame into a SurfaceView. The
 * touch overlay sends a PSP pad bitmask; a connected controller does the same
 * through Android's key/motion events and hides the overlay so it never covers
 * the game.
 */
public final class GameActivity extends Activity implements SurfaceHolder.Callback {
    private static final boolean runtimeLoaded;

    static {
        boolean loaded = false;
        try {
            System.loadLibrary("kon_runtime");
            loaded = true;
        } catch (UnsatisfiedLinkError error) {
            loaded = false;
        }
        runtimeLoaded = loaded;
    }

    public static final String EXTRA_ROOT = "root";
    public static final String EXTRA_LANGUAGE = "language";
    public static final String EXTRA_MODULE = "module";

    private static final int PSP_SELECT = 0x1;
    private static final int PSP_START = 0x8;
    private static final int PSP_UP = 0x10;
    private static final int PSP_RIGHT = 0x20;
    private static final int PSP_DOWN = 0x40;
    private static final int PSP_LEFT = 0x80;
    private static final int PSP_L = 0x100;
    private static final int PSP_R = 0x200;
    private static final int PSP_TRIANGLE = 0x1000;
    private static final int PSP_CIRCLE = 0x2000;
    private static final int PSP_CROSS = 0x4000;
    private static final int PSP_SQUARE = 0x8000;

    private SurfaceView surfaceView;
    private TouchControlsView touchControls;
    private TextView status;
    private TextView fpsLabel;
    private static native double nativeFps();
    private boolean fpsEnabled = true;
    private final Runnable updateFps = new Runnable() {
        @Override public void run() {
            if (!resumed || !runtimeLoaded) return;
            if (!fpsEnabled) {
                fpsLabel.setVisibility(View.GONE);
                return;
            }
            double rate = nativeFps();
            fpsLabel.setVisibility(rate > 0 ? View.VISIBLE : View.GONE);
            if (rate > 0) fpsLabel.setText(String.format(java.util.Locale.ROOT, "%.1f FPS", rate));
            fpsLabel.postDelayed(this, 1000);
        }
    };
    private String root;
    private String language;
    private String modulePath;
    private boolean surfaceReady;
    private boolean gameStarted;
    private boolean resumed;
    private InputManager inputManager;
    private final Map<Integer, PadInputState> pads = new HashMap<>();
    private final Handler main = new Handler(Looper.getMainLooper());

    private final InputManager.InputDeviceListener deviceListener = new InputManager.InputDeviceListener() {
        @Override
        public void onInputDeviceAdded(int deviceId) {
            updateGamepadVisibility();
        }

        @Override
        public void onInputDeviceRemoved(int deviceId) {
            pads.remove(deviceId);
            if (runtimeLoaded) nativeGamepad(deviceId, "", 0, 128, 128, false);
            updateGamepadVisibility();
        }

        @Override
        public void onInputDeviceChanged(int deviceId) {
            updateGamepadVisibility();
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        root = getIntent().getStringExtra(EXTRA_ROOT);
        language = getIntent().getStringExtra(EXTRA_LANGUAGE);
        modulePath = getIntent().getStringExtra(EXTRA_MODULE);
        if (language == null || language.isEmpty()) {
            language = "en";
        }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        inputManager = (InputManager) getSystemService(Context.INPUT_SERVICE);
        buildUi();
        hideSystemUi();
    }

    private void buildUi() {
        final FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(0xFF000000);

        surfaceView = new SurfaceView(this);
        surfaceView.getHolder().addCallback(this);
        surfaceView.setFocusable(true);
        surfaceView.setFocusableInTouchMode(true);
        final AspectRatioLayout screen = new AspectRatioLayout(this, 480f / 272f);
        screen.addView(surfaceView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        frame.addView(screen, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        touchControls = new TouchControlsView(this);
        touchControls.setCallback((buttons, x, y, active) -> {
            if (runtimeLoaded) nativeTouch(buttons, x, y, active);
        });
        final FrameLayout.LayoutParams touchParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT);
        frame.addView(touchControls, touchParams);

        // Draw at physical screen resolution, independent of the PSP surface.
        fpsLabel = new TextView(this);
        fpsLabel.setVisibility(View.GONE);
        fpsLabel.setTypeface(android.graphics.Typeface.create("sans-serif-medium", 0));
        fpsLabel.setTextColor(0xFFFFFFFF);
        frame.addView(fpsLabel, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.START));
        applyFpsStyle();

        status = new TextView(this);
        status.setTextColor(0xFFFFFFFF);
        status.setTextSize(16f);
        status.setPadding(dp(20), dp(20), dp(20), dp(20));
        status.setVisibility(View.GONE);
        frame.addView(status, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT));

        final TextView help = new TextView(this);
        help.setText(R.string.help_button);
        help.setContentDescription(getString(R.string.help_description));
        help.setTextSize(20f);
        help.setTextColor(0xFFFFFFFF);
        help.setGravity(Gravity.CENTER);
        help.setBackgroundColor(0x66000000);
        help.setOnClickListener(view -> HelpDialog.show(this));
        final FrameLayout.LayoutParams helpParams = new FrameLayout.LayoutParams(
                dp(40), dp(40), Gravity.TOP | Gravity.END);
        helpParams.topMargin = dp(8);
        helpParams.rightMargin = dp(8);
        frame.addView(help, helpParams);

        setContentView(frame);
        surfaceView.requestFocus();
    }

    private void hideSystemUi() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            final WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            | View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        applyFpsStyle();
        fpsLabel.removeCallbacks(updateFps);
        fpsLabel.post(updateFps);
        touchControls.loadPreferences();
        if (runtimeLoaded) nativeFocus(true);
        if (inputManager != null) {
            inputManager.registerInputDeviceListener(deviceListener, null);
        }
        updateGamepadVisibility();
        startGameIfReady();
    }

    @Override
    protected void onPause() {
        resumed = false;
        fpsLabel.removeCallbacks(updateFps);
        releaseInputs();
        if (runtimeLoaded) nativeFocus(false);
        if (inputManager != null) {
            inputManager.unregisterInputDeviceListener(deviceListener);
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (runtimeLoaded) nativeStop();
        super.onDestroy();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemUi();
        } else {
            releaseInputs();
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        hideSystemUi();
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        if (runtimeLoaded) nativeSurfaceCreated(holder.getSurface());
        surfaceReady = true;
        startGameIfReady();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (runtimeLoaded) nativeSurfaceChanged(holder.getSurface(), width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        if (runtimeLoaded) {
            nativeSurfaceDestroyed();
        }
    }

    private void startGameIfReady() {
        if (!surfaceReady || gameStarted || !resumed || root == null || root.isEmpty()
                || modulePath == null || modulePath.isEmpty()) {
            return;
        }
        if (!runtimeLoaded) {
            status.setText(R.string.play_no_library);
            status.setVisibility(View.VISIBLE);
            return;
        }
        gameStarted = nativeStart(root, language, modulePath);
        if (!gameStarted) {
            final String detail = nativeLastError();
            status.setText(detail == null || detail.isEmpty()
                    ? "No se pudo iniciar el juego. Revisa la instalación."
                    : "No se pudo iniciar el juego: " + detail);
            status.setVisibility(View.VISIBLE);
        }
    }

    private void updateGamepadVisibility() {
        boolean connected = false;
        if (inputManager != null) {
            for (int id : inputManager.getInputDeviceIds()) {
                final InputDevice device = inputManager.getInputDevice(id);
                if (isGamepad(device)) {
                    connected = true;
                    break;
                }
            }
        }
        if (connected) {
            touchControls.releaseAll();
            touchControls.setVisibility(View.GONE);
        } else {
            touchControls.setVisibility(View.VISIBLE);
        }
        applyFpsStyle();
    }

    private void applyFpsStyle() {
        if (fpsLabel == null) return;
        final java.io.File rootDir = (root != null && !root.isEmpty())
                ? new java.io.File(root) : new java.io.File(getFilesDir(), "root");
        final String showVal = GameSettings.get(rootDir, "show_fps");
        fpsEnabled = !"0".equals(showVal);
        if (!fpsEnabled) {
            fpsLabel.setVisibility(View.GONE);
        }
        final String pos = GameSettings.fpsPosition(rootDir);
        final String size = GameSettings.fpsSize(rootDir);
        final String style = GameSettings.fpsStyle(rootDir);

        final float textSp = "large".equals(size) ? 17f : "medium".equals(size) ? 14f : 11.5f;
        fpsLabel.setTextSize(textSp);
        final boolean pill = "pill".equals(style);
        if (pill) {
            android.graphics.drawable.GradientDrawable bg = new android.graphics.drawable.GradientDrawable();
            bg.setColor(0x9A120E20);
            bg.setCornerRadius(dp(10));
            bg.setStroke(Math.max(1, dp(1)), 0x44FFFFFF);
            fpsLabel.setBackground(bg);
            fpsLabel.setShadowLayer(0f, 0f, 0f, 0);
            fpsLabel.setPadding(dp(8), dp(3), dp(8), dp(3));
        } else {
            fpsLabel.setBackground(null);
            fpsLabel.setShadowLayer(dp(2), 0, dp(1), 0xFF100D21);
            fpsLabel.setPadding(dp(3), dp(2), dp(3), dp(2));
        }

        final int gravity;
        if ("top_right".equals(pos)) gravity = Gravity.TOP | Gravity.END;
        else if ("bottom_left".equals(pos)) gravity = Gravity.BOTTOM | Gravity.START;
        else if ("bottom_right".equals(pos)) gravity = Gravity.BOTTOM | Gravity.END;
        else gravity = Gravity.TOP | Gravity.START;

        final FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, gravity);
        final boolean touchVisible = touchControls != null && touchControls.getVisibility() == View.VISIBLE;
        final int minSide = Math.min(getResources().getDisplayMetrics().widthPixels,
                getResources().getDisplayMetrics().heightPixels);
        if ("top_right".equals(pos)) {
            lp.topMargin = dp(12);
            lp.setMarginEnd(dp(56)); // keep clear of the top-right '?' help button
        } else if ("bottom_left".equals(pos)) {
            lp.bottomMargin = dp(6);
            lp.setMarginStart(touchVisible ? Math.max(dp(120), Math.round(minSide * 0.32f)) : dp(10));
        } else if ("bottom_right".equals(pos)) {
            lp.bottomMargin = dp(6);
            lp.setMarginEnd(touchVisible ? Math.max(dp(120), Math.round(minSide * 0.32f)) : dp(10));
        } else {
            lp.topMargin = dp(5);
            lp.setMarginStart(dp(10));
        }
        fpsLabel.setLayoutParams(lp);
    }

    private void releaseInputs() {
        if (touchControls != null) touchControls.releaseAll();
        if (runtimeLoaded) {
            for (int id : pads.keySet()) nativeGamepad(id, "", 0, 128, 128, false);
        }
        pads.clear();
    }

    private static boolean isGamepad(InputDevice device) {
        if (device == null) {
            return false;
        }
        final int sources = device.getSources();
        return (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_F1) {
            HelpDialog.show(this);
            return true;
        }
        if (runtimeLoaded && isGamepadKey(keyCode) && event.getDevice() != null) {
            pad(event.getDevice()).key(keyCode, button(keyCode), true);
            sendGamepad(event.getDevice());
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            if (runtimeLoaded) nativeStop();
            finish();
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (runtimeLoaded && isGamepadKey(keyCode) && event.getDevice() != null) {
            pad(event.getDevice()).key(keyCode, button(keyCode), false);
            sendGamepad(event.getDevice());
            return true;
        }
        return super.onKeyUp(keyCode, event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        final InputDevice device = event.getDevice();
        if (!runtimeLoaded || device == null || !isGamepad(device)) {
            return super.onGenericMotionEvent(event);
        }
        if (event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            pad(device).motion(event.getAxisValue(MotionEvent.AXIS_X),
                    event.getAxisValue(MotionEvent.AXIS_Y),
                    event.getAxisValue(MotionEvent.AXIS_HAT_X),
                    event.getAxisValue(MotionEvent.AXIS_HAT_Y));
            sendGamepad(device);
            return true;
        }
        return super.onGenericMotionEvent(event);
    }

    private static boolean isGamepadKey(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BUTTON_X:
            case KeyEvent.KEYCODE_BUTTON_Y:
            case KeyEvent.KEYCODE_BUTTON_L1:
            case KeyEvent.KEYCODE_BUTTON_R1:
            case KeyEvent.KEYCODE_BUTTON_L2:
            case KeyEvent.KEYCODE_BUTTON_R2:
            case KeyEvent.KEYCODE_BUTTON_START:
            case KeyEvent.KEYCODE_BUTTON_SELECT:
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                return true;
            default:
                return false;
        }
    }

    private void sendGamepad(InputDevice device) {
        if (device == null) {
            return;
        }
        // These are physical positions in the same layout that ButtonMap::route
        // expects. The native GamepadHub applies config/controls.ini once for
        // InputStyle.Xbox, so mapping the file again here would double-remap.
        // The Android editor writes [xbox] and leaves this physical path intact.
        final PadInputState state = pad(device);
        nativeGamepad(device.getId(), device.getName(), state.buttons(), state.x(), state.y(), true);
        touchControls.releaseAll();
        touchControls.setVisibility(View.GONE);
    }

    private PadInputState pad(InputDevice device) {
        PadInputState state = pads.get(device.getId());
        if (state == null) {
            state = new PadInputState();
            pads.put(device.getId(), state);
        }
        return state;
    }

    private static int button(int key) {
        switch (key) {
            case KeyEvent.KEYCODE_BUTTON_A: return PSP_CIRCLE;
            case KeyEvent.KEYCODE_BUTTON_B: return PSP_CROSS;
            case KeyEvent.KEYCODE_BUTTON_X: return PSP_SQUARE;
            case KeyEvent.KEYCODE_BUTTON_Y: return PSP_TRIANGLE;
            case KeyEvent.KEYCODE_BUTTON_L1: case KeyEvent.KEYCODE_BUTTON_L2: return PSP_L;
            case KeyEvent.KEYCODE_BUTTON_R1: case KeyEvent.KEYCODE_BUTTON_R2: return PSP_R;
            case KeyEvent.KEYCODE_BUTTON_START: return PSP_START;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return PSP_SELECT;
            case KeyEvent.KEYCODE_DPAD_UP: return PSP_UP;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return PSP_RIGHT;
            case KeyEvent.KEYCODE_DPAD_DOWN: return PSP_DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return PSP_LEFT;
            default: return 0;
        }
    }

    /** Called from the native thread when the game asks for text (sceUtilityOsk). */
    public void requestTextInput(final String description, final String initial, final int limit) {
        runOnUiThread(() -> {
            final AtomicBoolean delivered = new AtomicBoolean(false);
            final java.util.function.BiConsumer<String, Boolean> deliver = (text, accepted) -> {
                if (delivered.compareAndSet(false, true) && runtimeLoaded) {
                    nativeTextResult(text, accepted);
                }
            };
            final EditText input = new EditText(this);
            input.setText(initial == null ? "" : initial);
            input.setSelection(input.getText().length());
            if (limit > 0 && limit < 1024) {
                input.setFilters(new InputFilter[]{new InputFilter.LengthFilter(limit)});
            }
            final AlertDialog dialog = new AlertDialog.Builder(this)
                    .setTitle(description == null || description.isEmpty() ? "Texto" : description)
                    .setView(input)
                    .setPositiveButton("Aceptar", (d, w) ->
                            deliver.accept(input.getText().toString(), true))
                    .setNegativeButton("Cancelar", (d, w) -> deliver.accept("", false))
                    .setOnCancelListener(d -> deliver.accept("", false))
                    .create();
            dialog.setOnDismissListener(d -> hideSystemUi());
            dialog.show();
            input.requestFocus();
        });
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    // ---------------------------------------------------------------- native

    /**
     * Ask the running runtime for video changes; it applies them at the next
     * vblank. 0 fps/scale and -1 fullscreen/showFps mean "leave unchanged".
     * Returns false when this build has no runtime (the settings are still
     * saved for the next start by SettingsActivity).
     */
    public static boolean requestVideo(int fps, int scale, int fullscreen, int showFps) {
        if (!runtimeLoaded) {
            return false;
        }
        try {
            nativeSetVideo(fps, scale, fullscreen, showFps);
            return true;
        } catch (UnsatisfiedLinkError error) {
            return false;
        }
    }

    /** Runtime's actual renderer: vulkan_resident, vulkan, cpu or unknown. */
    public static String rendererNameOrNull() {
        if (!runtimeLoaded) {
            return null;
        }
        try {
            return nativeRendererName();
        } catch (UnsatisfiedLinkError error) {
            return null;
        }
    }

    private static native String nativeRendererName();

    private static native void nativeSetVideo(int fps, int scale, int fullscreen, int showFps);

    private native boolean nativeStart(String root, String language, String module);

    private native String nativeLastError();

    private native void nativeStop();

    private native void nativeSurfaceCreated(Surface surface);

    private native void nativeSurfaceChanged(Surface surface, int width, int height);

    private native void nativeSurfaceDestroyed();

    private native void nativeFocus(boolean focused);

    private native void nativeTouch(int buttons, int x, int y, boolean active);

    private native void nativeGamepad(int deviceId, String name, int buttons, int x, int y, boolean connected);

    private native void nativeKey(int keyCode, boolean down);

    private native void nativeTextResult(String text, boolean accepted);
}
