package com.devz.mc360;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;

import java.util.ArrayList;

/**
 * Second-screen panel for dual-screen handhelds (AYN Thor and the like): while
 * the game runs on the main display, the other display shows coordinates, a
 * trail map of where you have walked, the hotbar (tap a slot to select it) and
 * buttons for inventory, crafting and the rest. Phones have no second display,
 * so nothing is shown there.
 *
 * Buttons press a virtual controller inside the runtime (the "app pad"), so
 * they behave exactly like the matching pad buttons.
 */
public final class BottomScreen implements DisplayManager.DisplayListener {
    private static final String TAG = "MC360Bottom";

    // XInput button bits.
    static final int DPAD_UP = 0x0001, DPAD_DOWN = 0x0002, DPAD_LEFT = 0x0004, DPAD_RIGHT = 0x0008;
    static final int START = 0x0010, BACK = 0x0020, LTHUMB = 0x0040, RTHUMB = 0x0080;
    static final int LB = 0x0100, RB = 0x0200, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;

    static native void nativePress(int buttons, int ms);
    static native void nativeHold(int buttons);
    static native void nativeTriggers(int lt, int rt);
    static native void nativeSelect(int slot);
    static native boolean nativeSnapshot(float[] out);

    private final Activity activity;
    private final DisplayManager displays;
    private Presentation presentation;

    BottomScreen(Activity activity) {
        this.activity = activity;
        this.displays = (DisplayManager) activity.getSystemService(Context.DISPLAY_SERVICE);
    }

    /** Test aid: draw the panel over the main display (launch extra mc360_panel_inline). */
    void showInline() {
        activity.addContentView(new PanelView(activity),
                new android.view.ViewGroup.LayoutParams(-1, -1));
    }

    void start() {
        displays.registerDisplayListener(this, new Handler(Looper.getMainLooper()));
        show();
    }

    void stop() {
        displays.unregisterDisplayListener(this);
        dismiss();
    }

    private Display secondDisplay() {
        Display main = activity.getWindowManager().getDefaultDisplay();
        for (Display d : displays.getDisplays()) {
            if (d.getDisplayId() != main.getDisplayId() && d.isValid()) {
                return d;
            }
        }
        return null;
    }

    private void show() {
        Display display = secondDisplay();
        if (display == null) {
            dismiss();
            return;
        }
        if (presentation != null && presentation.getDisplay().getDisplayId() == display.getDisplayId()) {
            return;
        }
        dismiss();
        try {
            presentation = new Panel(activity, display);
            presentation.show();
            Log.i(TAG, "panel on display " + display.getDisplayId() + " (" + display.getName() + ")");
        } catch (RuntimeException e) {
            Log.w(TAG, "cannot show the panel on display " + display.getDisplayId(), e);
            presentation = null;
        }
    }

    private void dismiss() {
        if (presentation != null) {
            presentation.dismiss();
            presentation = null;
        }
    }

    @Override public void onDisplayAdded(int id) { show(); }
    @Override public void onDisplayRemoved(int id) { show(); }
    @Override public void onDisplayChanged(int id) { }

    private static final class Panel extends Presentation {
        Panel(Context outer, Display display) { super(outer, display); }

        @Override
        protected void onCreate(Bundle state) {
            super.onCreate(state);
            // Touch only: never take focus from the game window, or the
            // built-in controls would start going to this panel.
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            setContentView(new PanelView(getContext()));
        }
    }

    /** One button on the panel. */
    private static final class Key {
        final String label;
        final int buttons;
        final boolean toggle;   // stays held until tapped again (sneak)
        final int trigger;      // 1 = LT, 2 = RT: held while the finger is down
        boolean on;
        final RectF rect = new RectF();
        Key(String label, int buttons, boolean toggle, int trigger) {
            this.label = label; this.buttons = buttons; this.toggle = toggle; this.trigger = trigger;
        }
    }

    private static final class PanelView extends View {
        private final float[] snap = new float[23];
        private boolean live;
        private final ArrayList<float[]> trail = new ArrayList<>();
        private final Key[] keys = {
            new Key("Inventory", BottomScreen.Y, false, 0),
            new Key("Crafting", BottomScreen.X, false, 0),
            new Key("Drop", BottomScreen.B, false, 0),
            new Key("Pause", START, false, 0),
            new Key("Sneak", RTHUMB, true, 0),
            new Key("Camera", LTHUMB, false, 0),
            new Key("Jump", BottomScreen.A, false, 0),
            new Key("Players", BACK, false, 0),
            new Key("Use", 0, false, 1),
            new Key("Attack", 0, false, 2),
            new Key("\u25C0 Slot", LB, false, 0),
            new Key("Slot \u25B6", RB, false, 0),
        };
        private final RectF[] slots = new RectF[9];
        private final RectF mapRect = new RectF();
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Handler handler = new Handler(Looper.getMainLooper());
        private int heldButtons;      // from toggles
        private int lt, rt;
        private final Runnable tick = new Runnable() {
            @Override public void run() {
                refresh();
                handler.postDelayed(this, 100);
            }
        };

        PanelView(Context context) {
            super(context);
            for (int i = 0; i < 9; i++) slots[i] = new RectF();
            stroke.setStyle(Paint.Style.STROKE);
            text.setColor(Color.WHITE);
            text.setTextAlign(Paint.Align.CENTER);
            setBackgroundColor(Color.rgb(28, 24, 20));
        }

        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            handler.post(tick);
        }

        @Override protected void onDetachedFromWindow() {
            handler.removeCallbacks(tick);
            // Leave nothing pressed behind.
            heldButtons = 0; lt = 0; rt = 0;
            try { nativeHold(0); nativeTriggers(0, 0); } catch (UnsatisfiedLinkError ignored) { }
            super.onDetachedFromWindow();
        }

        private void refresh() {
            boolean now;
            try {
                now = nativeSnapshot(snap);
            } catch (UnsatisfiedLinkError e) {
                now = false;   // game library not loaded yet
            }
            if (now) {
                float x = snap[20], z = snap[22];
                float[] last = trail.isEmpty() ? null : trail.get(trail.size() - 1);
                if (last == null || Math.hypot(x - last[0], z - last[1]) >= 1.0) {
                    if (last != null && Math.hypot(x - last[0], z - last[1]) > 64) {
                        trail.clear();   // new world or teleport
                    }
                    trail.add(new float[] { x, z });
                    if (trail.size() > 2000) trail.remove(0);
                }
            } else if (live) {
                trail.clear();
            }
            live = now;
            invalidate();
        }

        @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
            float pad = w * 0.03f;
            float top = h * 0.07f;                 // coordinates line
            float mapH = h * 0.30f;
            mapRect.set(pad, top, w - pad, top + mapH);
            float gridTop = mapRect.bottom + pad;
            float hotbarH = Math.min((w - 2 * pad) / 9f, h * 0.14f);
            float gridBottom = h - pad - hotbarH - pad;
            int cols = 4, rows = keys.length / cols;
            float cw = (w - pad * (cols + 1)) / cols;
            float ch = (gridBottom - gridTop - pad * (rows - 1)) / rows;
            for (int i = 0; i < keys.length; i++) {
                int c = i % cols, r = i / cols;
                float l = pad + c * (cw + pad), t = gridTop + r * (ch + pad);
                keys[i].rect.set(l, t, l + cw, t + ch);
            }
            float sw = (w - 2 * pad) / 9f;
            float st = h - pad - hotbarH;
            for (int i = 0; i < 9; i++) {
                slots[i].set(pad + i * sw + 3, st, pad + (i + 1) * sw - 3, st + hotbarH);
            }
            text.setTextSize(Math.max(18f, h * 0.026f));
        }

        @Override protected void onDraw(Canvas canvas) {
            int w = getWidth(), h = getHeight();
            float ts = text.getTextSize();

            // Coordinates.
            text.setTextAlign(Paint.Align.CENTER);
            text.setColor(Color.WHITE);
            text.setTextSize(ts * 1.15f);
            String coords = live
                ? String.format("X %.1f   Y %.1f   Z %.1f", snap[20], snap[21], snap[22])
                : "Waiting for a world\u2026";
            canvas.drawText(coords, w / 2f, h * 0.05f, text);
            text.setTextSize(ts);

            drawMap(canvas);

            // Buttons.
            for (Key k : keys) {
                boolean on = k.on;
                fill.setColor(on ? Color.rgb(96, 128, 64) : Color.rgb(70, 62, 54));
                canvas.drawRoundRect(k.rect, 16, 16, fill);
                stroke.setColor(Color.rgb(150, 140, 120));
                stroke.setStrokeWidth(3);
                canvas.drawRoundRect(k.rect, 16, 16, stroke);
                text.setColor(Color.WHITE);
                float fit = Math.min(1f, (k.rect.width() - 16) / Math.max(1f, text.measureText(k.label)));
                text.setTextSize(ts * fit);
                canvas.drawText(k.label, k.rect.centerX(), k.rect.centerY() + ts * fit * 0.35f, text);
                text.setTextSize(ts);
            }

            // Hotbar.
            int selected = live ? (int) snap[1] : -1;
            for (int i = 0; i < 9; i++) {
                RectF r = slots[i];
                fill.setColor(Color.rgb(60, 60, 60));
                canvas.drawRect(r, fill);
                stroke.setStrokeWidth(i == selected ? 7 : 3);
                stroke.setColor(i == selected ? Color.WHITE : Color.rgb(110, 110, 110));
                canvas.drawRect(r, stroke);
                int id = live ? (int) snap[2 + i * 2] : 0;
                int count = live ? (int) snap[3 + i * 2] : 0;
                if (id != 0) {
                    text.setTextSize(ts * 0.62f);
                    text.setColor(Color.rgb(235, 235, 235));
                    drawWrapped(canvas, ItemNames.name(id), r);
                    if (count > 1) {
                        text.setTextAlign(Paint.Align.RIGHT);
                        text.setTextSize(ts * 0.8f);
                        text.setColor(Color.WHITE);
                        canvas.drawText(Integer.toString(count), r.right - 6, r.bottom - 8, text);
                        text.setTextAlign(Paint.Align.CENTER);
                    }
                    text.setTextSize(ts);
                }
            }
            if (live) {
                int id = (int) snap[2 + selected * 2];
                text.setColor(Color.rgb(255, 255, 160));
                canvas.drawText(id != 0 ? ItemNames.name(id) : "", w / 2f, slots[0].top - ts * 0.4f, text);
            }
        }

        private void drawWrapped(Canvas canvas, String name, RectF r) {
            String[] words = name.split(" ");
            float line = text.getTextSize() * 1.05f;
            float y = r.top + line;
            StringBuilder cur = new StringBuilder();
            for (String word : words) {
                String next = cur.length() == 0 ? word : cur + " " + word;
                if (text.measureText(next) > r.width() - 8 && cur.length() > 0) {
                    canvas.drawText(cur.toString(), r.centerX(), y, text);
                    y += line;
                    cur = new StringBuilder(word);
                    if (y > r.bottom - line * 0.3f) return;
                } else {
                    cur = new StringBuilder(next);
                }
            }
            canvas.drawText(cur.toString(), r.centerX(), y, text);
        }

        /** Trail map: the path walked, north up, the player in the centre. */
        private void drawMap(Canvas canvas) {
            fill.setColor(Color.rgb(44, 58, 38));
            canvas.drawRoundRect(mapRect, 18, 18, fill);
            stroke.setColor(Color.rgb(150, 140, 120));
            stroke.setStrokeWidth(3);
            canvas.drawRoundRect(mapRect, 18, 18, stroke);
            if (!live) return;
            float cx = mapRect.centerX(), cy = mapRect.centerY();
            float px = snap[20], pz = snap[22];
            float scale = 3f;  // pixels per block
            canvas.save();
            canvas.clipRect(mapRect);
            // Grid every 16 blocks (chunk borders).
            stroke.setStrokeWidth(1);
            stroke.setColor(Color.rgb(58, 74, 50));
            float span = mapRect.width() / scale / 2 + 16;
            for (float gx = (float) Math.floor((px - span) / 16) * 16; gx < px + span; gx += 16) {
                float sx = cx + (gx - px) * scale;
                canvas.drawLine(sx, mapRect.top, sx, mapRect.bottom, stroke);
            }
            for (float gz = (float) Math.floor((pz - span) / 16) * 16; gz < pz + span; gz += 16) {
                float sy = cy + (gz - pz) * scale;
                canvas.drawLine(mapRect.left, sy, mapRect.right, sy, stroke);
            }
            if (trail.size() > 1) {
                Path path = new Path();
                float[] p0 = trail.get(0);
                path.moveTo(cx + (p0[0] - px) * scale, cy + (p0[1] - pz) * scale);
                for (int i = 1; i < trail.size(); i++) {
                    float[] p = trail.get(i);
                    path.lineTo(cx + (p[0] - px) * scale, cy + (p[1] - pz) * scale);
                }
                stroke.setStrokeWidth(4);
                stroke.setColor(Color.rgb(230, 200, 90));
                canvas.drawPath(path, stroke);
            }
            fill.setColor(Color.WHITE);
            canvas.drawCircle(cx, cy, 9, fill);
            canvas.restore();
            text.setColor(Color.rgb(200, 200, 200));
            canvas.drawText("N", cx, mapRect.top + text.getTextSize() * 1.1f, text);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int action = e.getActionMasked();
            int index = e.getActionIndex();
            float x = e.getX(index), y = e.getY(index);
            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                for (int i = 0; i < 9; i++) {
                    if (slots[i].contains(x, y)) {
                        nativeSelect(i);
                        return true;
                    }
                }
                for (Key k : keys) {
                    if (!k.rect.contains(x, y)) continue;
                    if (k.toggle) {
                        k.on = !k.on;
                        heldButtons = k.on ? (heldButtons | k.buttons) : (heldButtons & ~k.buttons);
                        nativeHold(heldButtons);
                    } else if (k.trigger != 0) {
                        k.on = true;
                        if (k.trigger == 1) lt = 255; else rt = 255;
                        nativeTriggers(lt, rt);
                    } else {
                        k.on = true;
                        nativePress(k.buttons, 120);
                        postDelayed(() -> { k.on = false; invalidate(); }, 150);
                    }
                    invalidate();
                    return true;
                }
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP
                    || action == MotionEvent.ACTION_CANCEL) {
                // Release triggers whose finger lifted (or all, on cancel).
                for (Key k : keys) {
                    if (k.trigger == 0 || !k.on) continue;
                    if (action == MotionEvent.ACTION_CANCEL || k.rect.contains(x, y)
                            || action == MotionEvent.ACTION_UP) {
                        k.on = false;
                        if (k.trigger == 1) lt = 0; else rt = 0;
                    }
                }
                nativeTriggers(lt, rt);
                invalidate();
                return true;
            }
            return true;
        }
    }
}
