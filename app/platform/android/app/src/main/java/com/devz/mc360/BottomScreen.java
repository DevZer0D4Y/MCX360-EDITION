package com.devz.mc360;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.Rect;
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

import java.util.HashMap;

/**
 * Second-screen panel for dual-screen handhelds (AYN Thor and the like), laid
 * out like the console editions' touch screen: hearts, armour, hunger and
 * level, the hotbar (tap a slot to select it), the coordinates, a map of the
 * land around you, and buttons for the inventory, crafting and pause. Drawn
 * with the game's own pictures and font. Phones have no second display, so
 * nothing is shown there.
 *
 * A button opens its screen and closes it again. They press a virtual
 * controller inside the runtime (the "app pad"), like the real pad's buttons.
 */
public final class BottomScreen implements DisplayManager.DisplayListener {
    private static final String TAG = "MC360Bottom";

    static native void nativeToggle(int button);
    static native void nativeSelect(int slot);
    static native boolean nativeSnapshot(float[] out);
    static native int nativeMap(int version, int[] pixels, int[] origin);
    static native byte[] nativeGameFile(String path);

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
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            setContentView(new PanelView(getContext()));
            MC360Activity.hideSystemBars(getWindow());
        }
    }

    private static final class PanelView extends View {
        // The snapshot (mc360_panel.h).
        private static final int SELECTED = 1, SLOTS = 2, POS_X = 29, POS_Y = 30, POS_Z = 31,
                YAW = 32, HEALTH = 33, FOOD = 34, ARMOR = 35, LEVEL = 36, PROGRESS = 37, SIZE = 38;
        private static final int MAP = 128;

        // Everything is laid out on a canvas 320 wide, like the 3DS screen.
        private static final float WIDTH = 320f;
        private static final int FACE = 0xFFC6C6C6, LIGHT = 0xFFFFFFFF, DARK = 0xFF555555;
        private static final int SLOT_FACE = 0xFF8B8B8B, SLOT_DARK = 0xFF373737;

        private final float[] snap = new float[SIZE], shown = new float[SIZE];
        private boolean live, wasLive;
        private Bitmap font, icons, terrain, items, parchment, markers;
        private final int[] glyphWidth = new int[256];
        private final HashMap<Integer, Bitmap> pictures = new HashMap<>();
        private final int[] mapPixels = new int[MAP * MAP], mapOrigin = new int[2];
        private final Bitmap map = Bitmap.createBitmap(MAP, MAP, Bitmap.Config.ARGB_8888);
        private int mapVersion = -1;
        private boolean mapClose;
        private long nextLoad;

        private final RectF[] slots = new RectF[9];
        private final RectF mapRect = new RectF();
        private final RectF[] buttons = { new RectF(), new RectF(), new RectF() };
        private int pressed = -1;
        private float unit = 1f, height = 279f;
        private float statsY, hotbarY, xpY, coordsY;

        private final Paint fill = new Paint();
        private final Paint pixel = new Paint();   // no smoothing: pixel art
        private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Rect src = new Rect();
        private final RectF dst = new RectF();
        private final Handler handler = new Handler(Looper.getMainLooper());
        private final Runnable tick = new Runnable() {
            @Override public void run() {
                refresh();
                handler.postDelayed(this, 50);
            }
        };

        PanelView(Context context) {
            super(context);
            for (int i = 0; i < 9; i++) slots[i] = new RectF();
            pixel.setFilterBitmap(false);
            text.setTypeface(android.graphics.Typeface.MONOSPACE);
            setBackgroundColor(Color.BLACK);
        }

        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            handler.post(tick);
        }

        @Override protected void onDetachedFromWindow() {
            handler.removeCallbacks(tick);
            super.onDetachedFromWindow();
        }

        // ---- the game's pictures

        private static Bitmap load(String name) {
            for (String folder : new String[] { "res\\1_2_2\\", "res\\" }) {
                byte[] data = nativeGameFile(folder + name);
                if (data == null) continue;
                BitmapFactory.Options options = new BitmapFactory.Options();
                options.inScaled = false;
                Bitmap bitmap = BitmapFactory.decodeByteArray(data, 0, data.length, options);
                if (bitmap != null) return bitmap;
            }
            return null;
        }

        /** Once the game is running; tried again every second until all are there. */
        private void loadPictures() {
            long now = android.os.SystemClock.uptimeMillis();
            if (markers != null || now < nextLoad) return;
            nextLoad = now + 1000;
            if (font == null && (font = load("font\\default.png")) != null) measureFont();
            if (icons == null) icons = load("gui\\icons.png");
            if (terrain == null) terrain = load("terrain.png");
            if (items == null) items = load("gui\\items.png");
            if (parchment == null) parchment = load("misc\\mapbg.png");
            if (font != null && icons != null && terrain != null && items != null
                    && parchment != null) {
                markers = load("misc\\mapicons.png");
            }
            pictures.clear();
            invalidate();
        }

        private void measureFont() {
            int cell = font.getWidth() / 16;
            for (int c = 0; c < 256; c++) {
                int last = -1;
                for (int x = 0; x < cell; x++) {
                    for (int y = 0; y < cell; y++) {
                        if ((font.getPixel((c & 15) * cell + x, (c >> 4) * cell + y) >>> 24) > 16) last = x;
                    }
                }
                glyphWidth[c] = c == ' ' ? 4 : (last + 1) * 8 / cell + 1;
            }
        }

        // ---- state

        private void refresh() {
            try {
                loadPictures();
                live = nativeSnapshot(snap);
                int version = nativeMap(mapVersion, mapPixels, mapOrigin);
                if (version != mapVersion) {
                    mapVersion = version;
                    map.setPixels(mapPixels, 0, MAP, 0, 0, MAP, MAP);
                    if (live) invalidate();
                }
            } catch (UnsatisfiedLinkError e) {
                live = false;   // the game's library isn't loaded yet
            }
            if (live != wasLive || !java.util.Arrays.equals(snap, shown)) {
                wasLive = live;
                System.arraycopy(snap, 0, shown, 0, SIZE);
                invalidate();
            }
        }

        @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
            // A wide screen gets the panel in the middle, at 4:3.
            unit = Math.min(w / WIDTH, h / 240f);
            height = Math.min(h / unit, 300f);
            boolean roomy = height >= 262f;
            statsY = 8;
            hotbarY = roomy ? 31 : 28;
            xpY = hotbarY + 37;
            coordsY = xpY + (roomy ? 11 : 9);
            float top = coordsY + 16 + (roomy ? 7 : 5), side = Math.min(height - 8 - top, 176);
            mapRect.set(8, top, 8 + side, top + side);
            for (int i = 0; i < 9; i++) slots[i].set(8 + i * 34, hotbarY, 40 + i * 34, hotbarY + 32);
            float left = mapRect.right + 9, each = (side - 2 * 6) / 3;
            for (int i = 0; i < 3; i++) {
                buttons[i].set(left, top + i * (each + 6), 312, top + i * (each + 6) + each);
            }
        }

        // ---- drawing

        private void box(Canvas canvas, float x, float y, float w, float h, int color) {
            fill.setColor(color);
            canvas.drawRect(x, y, x + w, y + h, fill);
        }

        private void blit(Canvas canvas, Bitmap from, int sx, int sy, int sw, int sh, float x,
                          float y, float w, float h) {
            // Sheets of a higher resolution keep the same layout.
            int scale = Math.max(1, from.getWidth() / (from == font ? 128 : from == markers ? 32 : 256));
            src.set(sx * scale, sy * scale, (sx + sw) * scale, (sy + sh) * scale);
            dst.set(x, y, x + w, y + h);
            canvas.drawBitmap(from, src, dst, pixel);
        }

        /** A raised box: black outline, white top left, grey bottom right. */
        private void raised(Canvas canvas, float x, float y, float w, float h, boolean down) {
            box(canvas, x, y, w, h, Color.BLACK);
            box(canvas, x + 1, y + 1, w - 2, h - 2, down ? DARK : LIGHT);
            box(canvas, x + 3, y + 3, w - 4, h - 4, down ? LIGHT : DARK);
            box(canvas, x + 3, y + 3, w - 6, h - 6, down ? 0xFFA8A8A8 : FACE);
        }

        private float width(String s) {
            float w = 0;
            for (int i = 0; i < s.length(); i++) w += glyphWidth[s.charAt(i) & 255];
            return w;
        }

        private void glyphs(Canvas canvas, String s, float x, float y, int color) {
            pixel.setColorFilter(new PorterDuffColorFilter(color, PorterDuff.Mode.MULTIPLY));
            for (int i = 0; i < s.length(); i++) {
                int c = s.charAt(i) & 255;
                if (c != ' ') blit(canvas, font, (c & 15) * 8, (c >> 4) * 8, 8, 8, x, y, 8, 8);
                x += glyphWidth[c];
            }
            pixel.setColorFilter(null);
        }

        private void write(Canvas canvas, String s, float x, float y, int color) {
            if (font == null) {
                text.setColor(color);
                text.setTextSize(9);
                canvas.drawText(s, x, y + 8, text);
                return;
            }
            glyphs(canvas, s, x + 1, y + 1, 0xFF000000 | (color >> 2 & 0x3F3F3F));
            glyphs(canvas, s, x, y, color);
        }

        private void writeCentered(Canvas canvas, String s, float cx, float y, int color) {
            text.setTextSize(9);
            write(canvas, s, cx - (font == null ? text.measureText(s) : width(s)) / 2, y, color);
        }

        @Override protected void onDraw(Canvas canvas) {
            canvas.save();
            canvas.translate((getWidth() - WIDTH * unit) / 2, (getHeight() - height * unit) / 2);
            canvas.scale(unit, unit);
            raised(canvas, 0, 0, WIDTH, height, false);
            drawStats(canvas);
            drawHotbar(canvas);
            box(canvas, 3, coordsY, WIDTH - 6, 16, 0xFF3C3C3C);
            box(canvas, 3, coordsY, WIDTH - 6, 1, 0xFF282828);
            writeCentered(canvas, live
                    ? "X: " + (int) Math.floor(snap[POS_X]) + ", Y: "
                        + (int) Math.floor(snap[POS_Y] + 0.01f)
                        + ", Z: " + (int) Math.floor(snap[POS_Z])
                    : "Minecraft: Xbox 360 Edition", WIDTH / 2, coordsY + 4, Color.WHITE);
            drawMap(canvas);
            for (int i = 0; i < 3; i++) drawButton(canvas, i);
            canvas.restore();
        }

        /** Armour over the hearts on the left, hunger on the right, the level between. */
        private void drawStats(Canvas canvas) {
            if (icons == null) return;
            final float size = 11.25f, step = 10f;
            int health = live ? (int) snap[HEALTH] : 0, food = live ? (int) snap[FOOD] : 0;
            int armor = live ? (int) snap[ARMOR] : 0;
            for (int i = 0; i < 10; i++) {
                float x = 9 + i * step;
                if (armor > 0) {
                    int sx = armor >= i * 2 + 2 ? 34 : armor == i * 2 + 1 ? 25 : 16;
                    blit(canvas, icons, sx, 9, 9, 9, x, statsY - 1, size, size);
                }
                float y = armor > 0 ? statsY + 10 : statsY + 6;
                blit(canvas, icons, 16, 0, 9, 9, x, y, size, size);
                if (health >= i * 2 + 2) blit(canvas, icons, 52, 0, 9, 9, x, y, size, size);
                else if (health == i * 2 + 1) blit(canvas, icons, 61, 0, 9, 9, x, y, size, size);
                x = 311 - size - i * step;
                blit(canvas, icons, 16, 27, 9, 9, x, y, size, size);
                if (food >= i * 2 + 2) blit(canvas, icons, 52, 27, 9, 9, x, y, size, size);
                else if (food == i * 2 + 1) blit(canvas, icons, 61, 27, 9, 9, x, y, size, size);
            }
            // Experience, under the hotbar.
            blit(canvas, icons, 0, 64, 182, 5, 8, xpY, 304, 7);
            int filled = live ? Math.round(snap[PROGRESS] * 182) : 0;
            if (filled > 0) blit(canvas, icons, 0, 69, filled, 5, 8, xpY, filled * 304f / 182, 7);
            int level = live ? (int) snap[LEVEL] : 0;
            if (level > 0 && font != null) {
                String s = Integer.toString(level);
                float x = -width(s) / 2, y = statsY + 7;
                canvas.save();
                canvas.translate(WIDTH / 2, y);
                canvas.scale(1.4f, 1.4f);
                glyphs(canvas, s, x + 1, 0, Color.BLACK);
                glyphs(canvas, s, x - 1, 0, Color.BLACK);
                glyphs(canvas, s, x, 1, Color.BLACK);
                glyphs(canvas, s, x, -1, Color.BLACK);
                glyphs(canvas, s, x, 0, 0xFF80FF20);
                canvas.restore();
            }
        }

        private void drawHotbar(Canvas canvas) {
            int selected = live ? (int) snap[SELECTED] : -1;
            for (int i = 0; i < 9; i++) {
                float x = slots[i].left, y = slots[i].top;
                box(canvas, x, y, 32, 32, SLOT_DARK);
                box(canvas, x + 2, y + 2, 30, 30, LIGHT);
                box(canvas, x + 2, y + 2, 28, 28, SLOT_FACE);
                if (i == selected) {
                    for (int k = 0; k < 2; k++) {
                        int color = k == 0 ? 0xFF1C6010 : 0xFF50E030;
                        float in = k == 0 ? 2 : -1, thick = k == 0 ? 1 : 3, side = 32 - 2 * in;
                        box(canvas, x + in, y + in, side, thick, color);
                        box(canvas, x + in, y + 32 - in - thick, side, thick, color);
                        box(canvas, x + in, y + in, thick, side, color);
                        box(canvas, x + 32 - in - thick, y + in, thick, side, color);
                    }
                }
                if (!live) continue;
                int id = (int) snap[SLOTS + i * 3], count = (int) snap[SLOTS + i * 3 + 1];
                int damage = (int) snap[SLOTS + i * 3 + 2];
                if (id == 0) continue;
                Bitmap picture = picture(id, damage);
                if (picture != null) {
                    dst.set(x + 4, y + 4, x + 28, y + 28);
                    canvas.drawBitmap(picture, null, dst, pixel);
                }
                float wear = ItemIcons.wear(id, damage);
                if (wear >= 0) {
                    box(canvas, x + 5, y + 26, 22, 2, Color.BLACK);
                    box(canvas, x + 5, y + 26, 22 * (1 - wear), 1,
                            Color.rgb((int) (255 * wear), (int) (255 * (1 - wear)), 0));
                }
                if (count > 1) {
                    String s = Integer.toString(count);
                    write(canvas, s, x + 31 - (font == null ? 6 * s.length() : width(s)), y + 22,
                            Color.WHITE);
                }
            }
        }

        // ---- item pictures

        private Bitmap picture(int id, int damage) {
            // Tools: the wear is drawn on top, the picture stays the same.
            int key = id << 16 | (ItemIcons.wear(id, 1) >= 0 ? 0 : damage & 0xFFFF);
            Bitmap known = pictures.get(key);
            if (known != null) return known;
            if (terrain == null || items == null) return null;
            Bitmap made;
            int top = ItemIcons.cube(id, damage, 0);
            if (top >= 0) {
                made = cube(id, damage, top, ItemIcons.cube(id, damage, 1));
            } else {
                int tile = id < 256 ? ItemIcons.flatBlock(id, damage) : ItemIcons.item(id, damage);
                if (tile < 0) return null;
                made = flat(id < 256 ? terrain : items, tile,
                        id < 256 ? ItemIcons.tint(id, damage, true) : 0xFFFFFFFF, id >= 256);
            }
            pictures.put(key, made);
            return made;
        }

        private static int shade(int c, int tint, float light) {
            int r = (int) ((c >> 16 & 255) * (tint >> 16 & 255) / 255 * light);
            int g = (int) ((c >> 8 & 255) * (tint >> 8 & 255) / 255 * light);
            int b = (int) ((c & 255) * (tint & 255) / 255 * light);
            return c & 0xFF000000 | r << 16 | g << 8 | b;
        }

        private static Bitmap flat(Bitmap sheet, int tile, int tint, boolean item) {
            int size = sheet.getWidth() / 16;
            int[] p = new int[size * size];
            sheet.getPixels(p, 0, size, tile % 16 * size, tile / 16 * size, size, size);
            for (int i = 0; i < p.length; i++) {
                // The clock's sky is a placeholder colour in the sheet.
                if (item && (p[i] & 0xFFFFFF) == 0xFF00FF) p[i] = 0xFF7BA4FF;
                p[i] = shade(p[i], tint, 1f);
            }
            return Bitmap.createBitmap(p, size, size, Bitmap.Config.ARGB_8888);
        }

        /** A block as the game's inventory shows it: from a corner, lit from the top. */
        private Bitmap cube(int id, int damage, int top, int side) {
            final int s = 96, tile = terrain.getWidth() / 16;
            float h = ItemIcons.height(id);
            int topTint = ItemIcons.tint(id, damage, true), sideTint = ItemIcons.tint(id, damage, false);
            int[] out = new int[s * s];
            for (int y = 0; y < s; y++) {
                for (int x = 0; x < s; x++) {
                    float fx = (x + 0.5f) / s, fy = (y + 0.5f) / s;
                    float ty = fy - (1 - h) / 2;   // a lower block's top is further down
                    float u = (4 * ty + 2 * fx - 1) / 2, v = (4 * ty - 2 * fx + 1) / 2;
                    int which = side, tint = sideTint;
                    float light;
                    if (u >= 0 && u < 1 && v >= 0 && v < 1) {
                        which = top; tint = topTint; light = 1f;
                    } else if (fx < 0.5f) {
                        u = 2 * fx; v = (fy - 0.25f - u * 0.25f) * 2; light = 0.8f;
                    } else {
                        u = 2 * (fx - 0.5f); v = (fy - 0.5f + u * 0.25f) * 2; light = 0.6f;
                    }
                    if (u < 0 || u >= 1 || v >= 1 || v < (which == top && light == 1f ? 0 : 1 - h)) continue;
                    int c = terrain.getPixel(which % 16 * tile + (int) (u * tile),
                            which / 16 * tile + (int) (v * tile));
                    if ((c >>> 24) > 16) out[y * s + x] = shade(c, tint, light);
                }
            }
            return Bitmap.createBitmap(out, s, s, Bitmap.Config.ARGB_8888);
        }

        // ---- map and buttons

        /** Drawn like a held map: parchment, the land seen so far, and the player's arrow. */
        private void drawMap(Canvas canvas) {
            float side = mapRect.width(), inset = side * 7 / 142, area = side - 2 * inset;
            if (parchment != null) {
                canvas.drawBitmap(parchment, null, mapRect, pixel);
            } else {
                box(canvas, mapRect.left, mapRect.top, side, side, 0xFFE2D6AE);
            }
            if (!live) return;
            float px = snap[POS_X] - mapOrigin[0], pz = snap[POS_Z] - mapOrigin[1];
            // Near: 64 blocks across, else all 128, always inside the map.
            float across = mapClose ? 64 : 112;
            float x0 = Math.max(0, Math.min(MAP - across, px - across / 2));
            float z0 = Math.max(0, Math.min(MAP - across, pz - across / 2));
            float scale = area / across;
            canvas.save();
            canvas.clipRect(mapRect.left + inset, mapRect.top + inset, mapRect.right - inset,
                    mapRect.bottom - inset);
            dst.set(0, 0, MAP * scale, MAP * scale);
            dst.offset(mapRect.left + inset - x0 * scale, mapRect.top + inset - z0 * scale);
            canvas.drawBitmap(map, null, dst, pixel);
            canvas.restore();
            if (px < x0 || pz < z0 || px > x0 + across || pz > z0 + across) return;
            canvas.save();
            canvas.translate(mapRect.left + inset + (px - x0) * scale,
                    mapRect.top + inset + (pz - z0) * scale);
            // Yaw 0 faces south, down on the map; sixteen steps like the game.
            canvas.rotate(Math.round(snap[YAW] / 22.5f) * 22.5f + 180);
            if (markers != null) {
                blit(canvas, markers, 0, 0, 8, 8, -6, -6, 12, 12);
            } else {
                box(canvas, -2, -4, 4, 8, Color.WHITE);
            }
            canvas.restore();
        }

        private void drawButton(Canvas canvas, int i) {
            RectF r = buttons[i];
            boolean down = pressed == i;
            raised(canvas, r.left, r.top, r.width(), r.height(), down);
            float cx = r.centerX(), cy = r.centerY() + (down ? 1 : 0);
            if (i == 2) {
                for (int k = 0; k < 2; k++) {
                    float x = k == 0 ? cx - 12 : cx + 4;
                    box(canvas, x, cy - 13, 8, 26, 0xFF8B8B8B);
                    box(canvas, x, cy - 13, 8, 2, 0xFF5A5A5A);
                }
            } else if (terrain != null) {
                int tile = i == 0 ? 27 : 43;   // a chest's front, a crafting table's top
                box(canvas, cx - 17, cy - 17, 34, 34, 0xFF202020);
                blit(canvas, terrain, tile % 16 * 16, tile / 16 * 16, 16, 16, cx - 16, cy - 16, 32, 32);
            } else {
                writeCentered(canvas, i == 0 ? "Inventory" : "Crafting", cx, cy - 4, Color.WHITE);
            }
        }

        // ---- touch

        @Override public boolean onTouchEvent(MotionEvent e) {
            int action = e.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                float x = (e.getX(e.getActionIndex()) - (getWidth() - WIDTH * unit) / 2) / unit;
                float y = (e.getY(e.getActionIndex()) - (getHeight() - height * unit) / 2) / unit;
                try {
                    for (int i = 0; i < 9; i++) {
                        if (x >= slots[i].left - 1 && x < slots[i].left + 33
                                && y >= hotbarY - 2 && y < hotbarY + 35) {
                            nativeSelect(i);
                            return true;
                        }
                    }
                    for (int i = 0; i < 3; i++) {
                        if (!buttons[i].contains(x, y)) continue;
                        nativeToggle(i);
                        pressed = i;
                        invalidate();
                        postDelayed(() -> { pressed = -1; invalidate(); }, 150);
                        return true;
                    }
                } catch (UnsatisfiedLinkError ignored) {
                    return true;   // the game's library isn't loaded yet
                }
                if (mapRect.contains(x, y)) {
                    mapClose = !mapClose;
                    invalidate();
                }
            }
            return true;
        }
    }
}
