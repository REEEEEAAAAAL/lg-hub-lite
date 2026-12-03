#include "window_theme.hpp"
#include <dwmapi.h>

namespace lgh::gui {
Palette apply_window_theme(HWND hwnd) {
    Palette color{};
    HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
    const auto high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                              (contrast.dwFlags & HCF_HIGHCONTRASTON);
    if (high_contrast) {
        const auto surface = GetSysColor(COLOR_WINDOW);
        const auto text = GetSysColor(COLOR_WINDOWTEXT);
        color = {.bg = surface, .panel = surface, .dpi_panel = surface, .dpi_card = surface,
                 .plot = surface, .dpi_plot = surface,
                 .field = surface, .raised = surface, .read_only = surface,
                 .border = text, .divider = text, .text = text, .secondary = text, .disabled = GetSysColor(COLOR_GRAYTEXT),
                 .accent = GetSysColor(COLOR_HIGHLIGHT), .on_accent = GetSysColor(COLOR_HIGHLIGHTTEXT),
                 .accent_bg = surface, .hover = surface, .pressed = surface, .warning = text, .ok = text,
                 .high_contrast = true};
    } else {
        // 档位卡片底色介于面板与凸起按钮之间，避免静态容器抢过内部输入槽与按钮的视觉重心。
        color = {.bg = RGB(10, 16, 24), .panel = RGB(24, 42, 61), .dpi_panel = RGB(21, 36, 52),
                 .dpi_card = RGB(28, 46, 66),
                 .plot = RGB(10, 18, 29), .dpi_plot = RGB(9, 16, 26),
                 .field = RGB(15, 28, 43), .raised = RGB(34, 53, 73), .read_only = RGB(21, 33, 47),
                 .border = RGB(87, 119, 151), .divider = RGB(48, 72, 96), .text = RGB(255, 255, 255),
                 .secondary = RGB(217, 228, 240), .disabled = RGB(125, 144, 161),
                 .accent = RGB(96, 223, 204), .on_accent = RGB(8, 36, 36), .accent_bg = RGB(20, 56, 58),
                 .hover = RGB(43, 67, 92), .pressed = RGB(19, 34, 50),
                 .warning = RGB(251, 196, 119), .ok = RGB(144, 210, 172), .high_contrast = false};
    }
    const BOOL dark = !high_contrast;
    const COLORREF caption = high_contrast ? DWMWA_COLOR_DEFAULT : color.bg;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    return color;
}

void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color) {
    SetDCPenColor(dc, color);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
}

/** 使用一条 GDI 描边绘制表面，圆角外侧由调用方先填入控件所在表面。 */
void rounded(HDC dc, RECT rect, int radius, COLORREF background, COLORREF border) {
    const auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, background);
    SetDCPenColor(dc, border);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}

/** 按现有表面色混合单像素明暗边，不需要位图、模糊滤镜或持续重绘。 */
COLORREF mix(COLORREF base, COLORREF tint, int percent) {
    const auto channel = [percent](int a, int b) { return (a * (100 - percent) + b * percent) / 100; };
    return RGB(channel(GetRValue(base), GetRValue(tint)), channel(GetGValue(base), GetGValue(tint)),
               channel(GetBValue(base), GetBValue(tint)));
}

/** 按钮上沿受光，输入槽和按下态反向受光。高对比度下只保留系统色描边。 */
void relief(HDC dc, RECT box, int radius, COLORREF face, COLORREF border,
            const Palette& palette, bool inset_face) {
    rounded(dc, box, radius, face, border);
    if (palette.high_contrast || box.right - box.left <= 2 * radius) return;
    const auto light = mix(face, palette.text, inset_face ? 4 : 8);
    const auto shade = mix(face, RGB(0, 0, 0), inset_face ? 32 : 22);
    const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    line(dc, box.left + radius, box.top + 1, box.right - radius, box.top + 1, inset_face ? shade : light);
    line(dc, box.left + radius, box.bottom - 2, box.right - radius, box.bottom - 2, inset_face ? light : shade);
    SelectObject(dc, pen);
}
}
