#pragma once
#include <windows.h>

namespace lgh::gui {
struct Palette {
    COLORREF bg, panel, dpi_panel, dpi_card, plot, dpi_plot, field, raised, read_only, border, divider, text, secondary, disabled;
    COLORREF accent, on_accent, accent_bg, hover, pressed, warning, ok;
    bool high_contrast;
};

/** 主界面与逐键窗口使用同一套系统高对比度、深色表面和标题栏配色。 */
Palette apply_window_theme(HWND window);
void fill(HDC, RECT, COLORREF);
void line(HDC, int x1, int y1, int x2, int y2, COLORREF);
void rounded(HDC, RECT, int radius, COLORREF background, COLORREF border);
COLORREF mix(COLORREF base, COLORREF tint, int percent);
void relief(HDC, RECT, int radius, COLORREF face, COLORREF border, const Palette&, bool inset_face = false);
}
