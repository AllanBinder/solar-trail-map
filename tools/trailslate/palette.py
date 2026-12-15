"""Reduce RGB tiles to the device palette: 4 gray levels, 0 = black .. 3 = white."""
import numpy as np
from PIL import Image

LEVELS = np.array([0, 85, 170, 255], dtype=np.uint8)  # display approximation of the 4 e-ink grays

BAYER4 = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], dtype=np.float32) / 16 - 0.46875


def to_tone(img, chroma_darken=0.0, black=0.0, white=1.0, gamma=1.0):
    """Float tone map (0 dark .. 1 light). chroma_darken pushes saturated colours (coloured lines, trails,
    labels drawn in colour) towards dark so they survive the grayscale squash."""
    a = np.asarray(img.convert("RGB"), dtype=np.float32) / 255.0
    lum = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    if chroma_darken:
        chroma = a.max(-1) - a.min(-1)
        lum = lum * (1.0 - chroma_darken * chroma)
    v = np.clip((lum - black) / max(white - black, 1e-6), 0, 1)
    if gamma != 1.0:
        v = v ** gamma
    return v


def quantize(v, thresholds=(0.25, 0.5, 0.75), dither="none"):
    """Map tone array (0..1) to levels 0..3. dither: none | bayer | fs (Floyd-Steinberg)."""
    t = np.asarray(thresholds, dtype=np.float32)
    if dither == "bayer":
        h, w = v.shape
        spread = 1.0 / 3.0  # one level step
        v = v + np.tile(BAYER4, (h // 4 + 1, w // 4 + 1))[:h, :w] * spread
        return np.searchsorted(t, v, side="right").astype(np.uint8)
    if dither == "fs":
        v = v.astype(np.float32).copy()
        h, w = v.shape
        out = np.zeros((h, w), np.uint8)
        centers = np.array([0, 1 / 3, 2 / 3, 1], np.float32)
        for y in range(h):
            row = v[y]
            for x in range(w):
                q = int(np.searchsorted(t, row[x], side="right"))
                out[y, x] = q
                e = row[x] - centers[q]
                if x + 1 < w:
                    row[x + 1] += e * 7 / 16
                if y + 1 < h:
                    if x > 0:
                        v[y + 1, x - 1] += e * 3 / 16
                    v[y + 1, x] += e * 5 / 16
                    if x + 1 < w:
                        v[y + 1, x + 1] += e * 1 / 16
        return out
    return np.searchsorted(t, v, side="right").astype(np.uint8)


# Presets for raster sources. Tuned by eye on Ba Vi tiles (previews/palette_*.png).
PRESETS = {
    # Plain luminance, even thresholds. Baseline for comparison only.
    "naive": dict(tone=dict(), thresholds=(0.25, 0.5, 0.75), dither="none"),
    # Brightness only with a chroma push. Hillshade speckles into blobs on OpenTopoMap; kept for comparison
    # and for grayscale sources.
    "tone": dict(tone=dict(chroma_darken=0.55, black=0.15, white=0.92), thresholds=(0.30, 0.58, 0.86),
                 dither="none"),
    "tone-dither": dict(tone=dict(chroma_darken=0.55, black=0.15, white=0.92), thresholds=(0.30, 0.58, 0.86),
                        dither="bayer"),
    # Our own renderer already draws in the 4 levels; this just snaps antialiased text edges.
    "native": dict(tone=dict(), thresholds=(1 / 6, 0.5, 5 / 6), dither="none"),
}


def levels_to_image(q):
    """Levels array (0..3) to an L-mode PIL image approximating the panel."""
    return Image.fromarray(LEVELS[q], "L")


def classify_topo(img, green_ratio=0.06, dark_lum=0.42, white_lum=0.62):
    """Hue-aware reduction for coloured topo styles (OpenTopoMap and similar).

    Brightness alone cannot separate forest tint from hillshade, so classify by colour:
    black = dark neutral ink (roads, labels, symbols); dark gray = water, contours and other coloured linework;
    light gray = vegetation tint (whatever its hillshade); white = everything else (paper, lit or shaded).
    """
    a = np.asarray(img.convert("RGB"), dtype=np.float32) / 255.0
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    mx = a.max(-1)
    mn = a.min(-1)
    lum = 0.299 * r + 0.587 * g + 0.114 * b
    sat = (mx - mn) / np.maximum(mx, 1e-3)
    out = np.full(lum.shape, 3, np.uint8)
    # vegetation: green to yellow-green, any brightness (hillshade only scales it)
    green = ((g - b) / np.maximum(mx, 1e-3) > 0.12) & (g >= r - 0.03) & (sat > green_ratio)
    blue = (b > r + 0.08) & (b >= g - 0.02) & (sat > 0.12)
    warm = (r > g + 0.06) & (r > b + 0.06) & (sat > 0.18)  # brown contours, red/magenta lines
    out[green] = 2
    out[(~green) & (lum < white_lum) & (sat < 0.25)] = 2      # gray features (built-up, rock)
    out[warm & (lum < 0.85)] = 1
    out[blue] = 1
    out[(lum < dark_lum) & ~blue] = 0
    return out


PRESETS["topo"] = dict(classifier=classify_topo)


def reduce_image(img, preset="topo", **override):
    p = dict(PRESETS[preset])
    p.update(override)
    if "classifier" in p:
        return p["classifier"](img)
    v = to_tone(img, **p.get("tone", {}))
    return quantize(v, p["thresholds"], p["dither"])
