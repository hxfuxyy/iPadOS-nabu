package org.hakios.installer;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import java.util.function.LongConsumer;

/** The tablet, its storage divided between Android and iPadOS. The line between them sets the size. */
final class SplitView extends View {
    private static final int BODY = 0xFF1B1C1E, EDGE = 0xFF3A3B3F, SEA = 0xFF0A0D1C, WAVE = 0xFF5B74F0;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF body = new RectF(), screen = new RectF(), ipad = new RectF();
    private final Path clip = new Path(), wave = new Path();
    private final float density;
    private final boolean dark;
    private long total, system, data, min, max;
    private float shown = -1, fill = 1;
    private boolean adjustable, dragging;
    private String androidName = "", androidSize = "", ipadName = "", ipadSize = "";
    private LongConsumer onChange;

    SplitView(Context context, boolean dark) {
        super(context);
        this.dark = dark;
        density = getResources().getDisplayMetrics().density;
        paint.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        setFocusable(true);
    }

    void onChange(LongConsumer listener) { onChange = listener; }

    void storage(long total, long system, long data, long min, long max, boolean adjustable) {
        this.total = total;
        this.system = system;
        this.data = data;
        this.min = min;
        this.max = max;
        this.adjustable = adjustable && max > min;
        setFocusable(this.adjustable);
        animateTo(target());
    }

    void labels(String androidName, String androidSize, String ipadName, String ipadSize) {
        this.androidName = androidName;
        this.androidSize = androidSize;
        this.ipadName = ipadName;
        this.ipadSize = ipadSize;
        setContentDescription(androidName + " " + androidSize + ", " + ipadName + " " + ipadSize);
        invalidate();
    }

    void filled(float part) {
        fill = Math.max(0, Math.min(1, part));
        invalidate();
    }

    private float target() {
        if (total <= 0 || system + data <= 0) return 0;
        return Math.max(.14f, Math.min(.86f, (system + data) / (float) total));
    }

    private void animateTo(float value) {
        if (shown < 0 || dragging || !android.animation.ValueAnimator.areAnimatorsEnabled()) shown = value;
        invalidate();
    }

    private boolean upright() { return body.height() > body.width(); }

    @Override protected void onSizeChanged(int w, int h, int oldWidth, int oldHeight) {
        float pad = 8 * density, width = w - 2 * pad, height = h - 2 * pad;
        float ratio = 254.7f / 166.3f;
        boolean tall = height > width;
        float longSide = tall ? Math.min(height, width * ratio) : Math.min(width, height * ratio);
        float shortSide = longSide / ratio;
        float bw = tall ? shortSide : longSide, bh = tall ? longSide : shortSide;
        body.set((w - bw) / 2, (h - bh) / 2, (w + bw) / 2, (h + bh) / 2);
        float bezel = shortSide * .043f;
        screen.set(body.left + bezel, body.top + bezel, body.right - bezel, body.bottom - bezel);
    }

    @Override protected void onDraw(Canvas canvas) {
        float unit = Math.min(body.width(), body.height());
        float outer = unit * .066f, inner = outer - unit * .043f + 2 * density;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(BODY);
        canvas.drawRoundRect(body, outer, outer, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(1.5f * density);
        paint.setColor(EDGE);
        canvas.drawRoundRect(body, outer, outer, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFF0A0A0B);
        float lens = unit * .0065f;
        if (upright()) canvas.drawCircle(body.centerX(), (body.top + screen.top) / 2, lens, paint);
        else canvas.drawCircle((body.left + screen.left) / 2, body.centerY(), lens, paint);

        canvas.save();
        clip.rewind();
        clip.addRoundRect(screen, inner, inner, Path.Direction.CW);
        canvas.clipPath(clip);
        paint.setColor(dark ? 0xFF2A2B2E : 0xFFDADBDE);
        canvas.drawRect(screen, paint);

        float goal = target();
        if (Math.abs(goal - shown) > .001f) {
            shown += (goal - shown) * .22f;
            postInvalidateOnAnimation();
        } else shown = goal;
        ipad.set(screen);
        if (upright()) ipad.bottom = screen.top + screen.height() * shown;
        else ipad.left = screen.right - screen.width() * shown;

        if (shown > 0) {
            canvas.save();
            canvas.clipRect(ipad);
            canvas.drawColor(dark ? 0xFF1D1E20 : 0xFFC9CACE);
            if (upright()) canvas.clipRect(ipad.left, ipad.top, ipad.right, ipad.top + ipad.height() * fill);
            else canvas.clipRect(ipad.right - ipad.width() * fill, ipad.top, ipad.right, ipad.bottom);
            canvas.drawColor(SEA);
            drawWaves(canvas);
            canvas.restore();
        }
        drawLabels(canvas);
        if (shown > 0 && adjustable) drawHandle(canvas);
        canvas.restore();
    }

    private void drawWaves(Canvas canvas) {
        float w = screen.width(), h = screen.height();
        float[][] curves = {
                {-.1f, .52f, .10f, .28f, .95f, .30f, .55f, -.08f},
                {-.1f, .58f, .35f, .40f, .62f, .46f, 1.1f, .22f},
                {-.1f, .86f, .30f, .52f, .80f, .74f, 1.1f, .46f},
                {.38f, 1.1f, .52f, .82f, .78f, .84f, 1.1f, .62f}};
        paint.setStyle(Paint.Style.STROKE);
        for (float[] c : curves) {
            wave.rewind();
            wave.moveTo(screen.left + c[0] * w, screen.top + c[1] * h);
            wave.cubicTo(screen.left + c[2] * w, screen.top + c[3] * h, screen.left + c[4] * w, screen.top + c[5] * h,
                    screen.left + c[6] * w, screen.top + c[7] * h);
            for (int band = 6; band >= 1; band--) {
                paint.setStrokeWidth(band * band * 2.4f * density);
                paint.setColor((WAVE & 0xFFFFFF) | (band == 1 ? 0x70000000 : 0x07000000));
                canvas.drawPath(wave, paint);
            }
        }
        paint.setStyle(Paint.Style.FILL);
    }

    private void drawLabels(Canvas canvas) {
        float pad = 20 * density;
        boolean room = shown > 0;
        int ink = dark ? 0xFFEDEDED : 0xFF1A1A1C, quiet = dark ? 0xFFA1A1A6 : 0xFF5A5A60;
        if (upright()) {
            if (room) label(canvas, screen.left + pad, screen.top + pad, ipadName, ipadSize, 0xFFFFFFFF, 0xFFC3CAEA, Paint.Align.LEFT);
            label(canvas, screen.left + pad, screen.bottom - pad - 40 * density, androidName, androidSize, ink, quiet, Paint.Align.LEFT);
        } else {
            label(canvas, screen.left + pad, screen.top + pad, androidName, androidSize, ink, quiet, Paint.Align.LEFT);
            if (room) label(canvas, screen.right - pad, screen.top + pad, ipadName, ipadSize, 0xFFFFFFFF, 0xFFC3CAEA, Paint.Align.RIGHT);
        }
    }

    private void label(Canvas canvas, float x, float y, String name, String size, int ink, int quiet, Paint.Align align) {
        paint.setTextAlign(align);
        paint.setTextSize(16 * density);
        paint.setColor(ink);
        canvas.drawText(name, x, y + 14 * density, paint);
        paint.setTextSize(14 * density);
        paint.setColor(quiet);
        canvas.drawText(size, x, y + 36 * density, paint);
    }

    private void drawHandle(Canvas canvas) {
        float thick = 2 * density, grip = 28 * density, across = 5 * density;
        paint.setColor(dark ? 0xFFFFFFFF : 0xFF2F45B8);
        if (upright()) {
            canvas.drawRect(screen.left, ipad.bottom - thick / 2, screen.right, ipad.bottom + thick / 2, paint);
            canvas.drawRoundRect(screen.centerX() - grip, ipad.bottom - across, screen.centerX() + grip, ipad.bottom + across, across, across, paint);
        } else {
            canvas.drawRect(ipad.left - thick / 2, screen.top, ipad.left + thick / 2, screen.bottom, paint);
            canvas.drawRoundRect(ipad.left - across, screen.centerY() - grip, ipad.left + across, screen.centerY() + grip, across, across, paint);
        }
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!adjustable) return false;
        float at = upright() ? event.getY() : event.getX();
        float line = upright() ? ipad.bottom : ipad.left;
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (Math.abs(at - line) > 40 * density) return false;
                dragging = true;
                getParent().requestDisallowInterceptTouchEvent(true);
                return true;
            case MotionEvent.ACTION_MOVE:
                if (!dragging) return false;
                float part = upright() ? (at - screen.top) / screen.height() : (screen.right - at) / screen.width();
                choose(Math.round((part * (double) total - system) / InstallPolicy.GIB));
                return true;
            case MotionEvent.ACTION_UP:
                performClick();
            case MotionEvent.ACTION_CANCEL:
                dragging = false;
                return true;
            default:
                return true;
        }
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }

    private void choose(long gib) {
        long value = Math.max(min, Math.min(max, gib));
        if (value * InstallPolicy.GIB != data && onChange != null) onChange.accept(value);
    }

    @Override public boolean onKeyDown(int key, KeyEvent event) {
        if (adjustable) {
            long now = data / InstallPolicy.GIB;
            if (key == KeyEvent.KEYCODE_DPAD_RIGHT || key == KeyEvent.KEYCODE_PLUS) { choose(now + 1); return true; }
            if (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_MINUS) { choose(now - 1); return true; }
        }
        return super.onKeyDown(key, event);
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        if (!adjustable) return;
        info.setClassName(android.widget.SeekBar.class.getName());
        info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT,
                min, max, data / InstallPolicy.GIB));
        info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD);
        info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD);
    }

    @Override public boolean performAccessibilityAction(int action, Bundle arguments) {
        if (adjustable && action == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD) { choose(data / InstallPolicy.GIB + 1); return true; }
        if (adjustable && action == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD) { choose(data / InstallPolicy.GIB - 1); return true; }
        return super.performAccessibilityAction(action, arguments);
    }
}
