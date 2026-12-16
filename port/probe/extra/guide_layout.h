#pragma once

static inline float guide_fit_scale(float width, float height, float authored_width, float authored_height)
{
    const float sx = width / authored_width, sy = height / authored_height;
    return sx < sy ? sx : sy;
}

// Anchor the side panel to the display, including the space outside the menu canvas.
static inline void guide_side_bounds(float x, float y, float height, float scale, bool home,
                                     float &left, float &top, float &right, float &bottom)
{
    left = 5.0f - x / scale;
    right = left + (home ? 338.0f : 580.0f);
    top = 5.0f - y / scale;
    bottom = (height - y) / scale - 5.0f;
}
