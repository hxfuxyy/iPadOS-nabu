package org.hakios.installer;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;

/** Lightweight glass surfaces over the app's own static backdrop. */
final class GlassDrawable extends Drawable {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF outline = new RectF();
    private final float radius, stroke;
    private final int top, bottom, shine, edge;
    private Shader fill, rim;
    private int alpha = 255;

    GlassDrawable(float radius, float stroke, int top, int bottom, int shine, int edge) {
        this.radius = radius;
        this.stroke = stroke;
        this.top = top;
        this.bottom = bottom;
        this.shine = shine;
        this.edge = edge;
    }

    @Override protected void onBoundsChange(Rect bounds) {
        if (bounds.isEmpty()) return;
        outline.set(bounds);
        outline.inset(stroke / 2, stroke / 2);
        fill = new LinearGradient(bounds.left, bounds.top, bounds.right, bounds.bottom,
                top, bottom, Shader.TileMode.CLAMP);
        rim = new LinearGradient(bounds.left, bounds.top, bounds.right * .7f + bounds.left * .3f,
                bounds.bottom, new int[]{shine, edge, edge, shine}, new float[]{0f, .42f, .76f, 1f},
                Shader.TileMode.CLAMP);
    }

    @Override public void draw(Canvas canvas) {
        if (fill == null || getBounds().isEmpty()) return;
        paint.setAlpha(alpha);
        paint.setShader(fill);
        paint.setStyle(Paint.Style.FILL);
        canvas.drawRoundRect(outline, radius, radius, paint);
        if (stroke > 0) {
            paint.setShader(rim);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(stroke);
            canvas.drawRoundRect(outline, radius, radius, paint);
        }
    }

    @Override public void setAlpha(int alpha) {
        this.alpha = alpha;
        invalidateSelf();
    }

    @Override public void setColorFilter(ColorFilter filter) {
        paint.setColorFilter(filter);
        invalidateSelf();
    }

    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }

    static final class Backdrop extends Drawable {
        private final Paint paint = new Paint(Paint.DITHER_FLAG);
        private Shader base, cyan, violet, jade;

        @Override protected void onBoundsChange(Rect bounds) {
            if (bounds.isEmpty()) return;
            float width = bounds.width(), height = bounds.height();
            base = new LinearGradient(0, 0, width, height, 0xFF101D31, 0xFF0D101F, Shader.TileMode.CLAMP);
            cyan = glow(width * .10f, height * .12f, Math.max(width * .60f, height * .32f), 0xBF236376);
            violet = glow(width * .92f, height * .37f, Math.max(width * .70f, height * .36f), 0xA958458D);
            jade = glow(width * .16f, height * .91f, Math.max(width * .72f, height * .35f), 0x99305468);
        }

        private Shader glow(float x, float y, float reach, int tint) {
            return new RadialGradient(x, y, reach, new int[]{tint, tint & 0x00FFFFFF}, null,
                    Shader.TileMode.CLAMP);
        }

        @Override public void draw(Canvas canvas) {
            if (base == null || getBounds().isEmpty()) return;
            int saved = canvas.save();
            canvas.translate(getBounds().left, getBounds().top);
            layer(canvas, base);
            layer(canvas, cyan);
            layer(canvas, violet);
            layer(canvas, jade);
            canvas.restoreToCount(saved);
        }

        private void layer(Canvas canvas, Shader gradient) {
            paint.setShader(gradient);
            canvas.drawRect(0, 0, getBounds().width(), getBounds().height(), paint);
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); invalidateSelf(); }
        @Override public void setColorFilter(ColorFilter filter) { paint.setColorFilter(filter); invalidateSelf(); }
        @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }
}
