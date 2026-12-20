package dev.peanuts.users;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

import dev.peanuts.ui.PUi;

/**
 * Tiles in as many columns as the grid's own width holds (Picture, Miis): every tile gets the same width and the gaps are even, so no tile is cut at the
 * edge however wide the page is or what stands beside it. A short list keeps the columns, and a row's tiles are as tall as its tallest. A centred grid
 * (Who's playing?) puts a row it does not fill in the middle.
 */
public final class TileGrid extends ViewGroup {
    private final int min, gap, max;
    private int cols = 1, tile;
    private boolean centred;

    public TileGrid(Context c, int minTileDp, int gapDp, int maxColumns) {
        super(c);
        min = PUi.dp(c, minTileDp);
        gap = PUi.dp(c, gapDp);
        max = maxColumns;
    }

    /** A row with fewer tiles than columns goes in the middle, not to the start */
    public TileGrid centred() { centred = true; return this; }

    /** How many tiles of at least min a row of width holds, with gap between them: one at least, max at most */
    static int columns(int width, int min, int gap, int max) { return Math.max(1, Math.min(max, (width + gap) / (min + gap))); }

    @Override protected void onMeasure(int ws, int hs) {
        int w = MeasureSpec.getSize(ws) - getPaddingLeft() - getPaddingRight();
        cols = columns(w, min, gap, max);
        tile = Math.max(0, (w - gap * (cols - 1)) / cols);
        int n = getChildCount(), h = 0;
        int across = MeasureSpec.makeMeasureSpec(tile, MeasureSpec.EXACTLY);
        for (int i = 0; i < n; i += cols) {
            int row = 0, end = Math.min(n, i + cols);
            for (int k = i; k < end; k++) {
                getChildAt(k).measure(across, MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                row = Math.max(row, getChildAt(k).getMeasuredHeight());
            }
            for (int k = i; k < end; k++) getChildAt(k).measure(across, MeasureSpec.makeMeasureSpec(row, MeasureSpec.EXACTLY));
            h += (i > 0 ? gap : 0) + row;
        }
        setMeasuredDimension(MeasureSpec.getSize(ws), resolveSize(h + getPaddingTop() + getPaddingBottom(), hs));
    }

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int n = getChildCount(), y = getPaddingTop();
        for (int i = 0; i < n; i += cols) {
            int x = getPaddingLeft(), row = 0, end = Math.min(n, i + cols);
            if (centred) x += (cols - (end - i)) * (tile + gap) / 2;
            for (int k = i; k < end; k++) {
                View v = getChildAt(k);
                v.layout(x, y, x + v.getMeasuredWidth(), y + v.getMeasuredHeight());
                x += v.getMeasuredWidth() + gap;
                row = Math.max(row, v.getMeasuredHeight());
            }
            y += row + gap;
        }
    }

    @Override protected ViewGroup.LayoutParams generateDefaultLayoutParams() {
        return new ViewGroup.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }
}
