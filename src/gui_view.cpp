#include "gui.hpp"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

namespace lgh::gui {
namespace {
constexpr auto physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"侧面后退键", L"侧面 DPI Shift 键", L"侧面前进键",
    L"滚轮左倾", L"滚轮右倾", L"顶部配置键", L"上方音量键", L"下方音量键"
});
constexpr auto modifier_names = std::to_array<const wchar_t*>({
    L"左 Ctrl", L"左 Shift", L"左 Alt", L"左 Win", L"右 Ctrl", L"右 Shift", L"右 Alt", L"右 Win"
});
constexpr std::array dpi_colors{RGB(235, 242, 250), RGB(255, 156, 84), RGB(73, 232, 214),
                                RGB(250, 228, 94), RGB(222, 142, 255)};
constexpr auto diagram_labels = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"后退键", L"DPI Shift", L"前进键",
    L"滚轮左倾", L"滚轮右倾", L"顶部配置键", L"上方音量键", L"下方音量键"
});

struct Callout {
    unsigned slot;
    RECT label;
    POINT point;
};

// 标签使用 400 × 184 画布坐标，热点使用裁切后实物图中的千分比坐标。
constexpr std::array<Callout, 8> top_callouts{{
    {0, {3, 5, 111, 31}, {380, 180}}, {9, {3, 46, 111, 72}, {211, 212}},
    {10, {3, 87, 111, 113}, {189, 285}}, {6, {3, 128, 111, 154}, {467, 272}},
    {1, {286, 5, 397, 31}, {775, 190}}, {2, {286, 46, 397, 72}, {571, 215}},
    {7, {286, 87, 397, 113}, {672, 272}}, {8, {286, 128, 397, 154}, {573, 470}}
}};
constexpr std::array<Callout, 3> side_callouts{{
    // 左侧原图顺时针转 90°，使鼠标前端朝上。原图的 (x, y) 映射到 (1000 - y, x)。
    {4, {9, 44, 125, 70}, {279, 370}}, {5, {9, 87, 125, 113}, {533, 467}},
    {3, {9, 130, 125, 156}, {613, 643}}
}};

std::span<const Callout> callouts(MouseView view) {
    return view == MouseView::top ? std::span<const Callout>(top_callouts) : std::span<const Callout>(side_callouts);
}

MouseView view_for_slot(unsigned slot) {
    return slot == 3 || slot == 4 || slot == 5 ? MouseView::side : MouseView::top;
}

POINT diagram_point(POINT point, RECT area) {
    return {MulDiv(point.x, area.right, 400), MulDiv(point.y, area.bottom, 184)};
}

/** 保持原图比例，在各视角预留的空间内居中，以便坐标始终和实物一致。 */
RECT photo_bounds(RECT area, MouseView view, const BITMAP& bitmap) {
    const auto limits = view == MouseView::top ? RECT{113, 1, 285, 181} : RECT{145, 1, 351, 181};
    const auto a = diagram_point({limits.left, limits.top}, area);
    const auto b = diagram_point({limits.right, limits.bottom}, area);
    int width = b.x - a.x, height = b.y - a.y;
    if (MulDiv(width, bitmap.bmHeight, bitmap.bmWidth) <= height) height = MulDiv(width, bitmap.bmHeight, bitmap.bmWidth);
    else width = MulDiv(height, bitmap.bmWidth, bitmap.bmHeight);
    const auto x = (a.x + b.x - width) / 2, y = (a.y + b.y - height) / 2;
    return {x, y, x + width, y + height};
}

POINT photo_point(POINT point, RECT bounds) {
    return {bounds.left + MulDiv(point.x, bounds.right - bounds.left, 1000),
            bounds.top + MulDiv(point.y, bounds.bottom - bounds.top, 1000)};
}

/** 实物图只使用已核对的 11 键板载布局。未知布局的可读数据仍使用协议槽位标签。 */
bool known_diagram(const Window& app) {
    return app.draft && app.draft->original.buttons.size() == physical.size() &&
        app.base->snapshot.caps.descriptor[1] == 3;
}

std::wstring slot_name(const Window& app, unsigned slot) {
    if (known_diagram(app)) return physical.at(slot);
    return L"协议槽位 " + std::to_wstring(slot);
}

/** 名称对应设备使用的 USB HID 键码，编码器支持的其他值保留数字名称。 */
std::wstring key_name(unsigned key) {
    if (key >= 4 && key <= 29) return std::wstring(1, static_cast<wchar_t>(L'A' + key - 4));
    if (key >= 30 && key <= 39) return std::wstring(1, L"1234567890"[key - 30]);
    if (key >= 58 && key <= 69) return L"F" + std::to_wstring(key - 57);
    if (key >= 104 && key <= 115) return L"F" + std::to_wstring(key - 91);
    constexpr auto common = std::to_array<const wchar_t*>({
        L"Enter", L"Esc", L"Backspace", L"Tab", L"空格", L"-", L"=", L"[", L"]", L"\\", L"非美式 #",
        L";", L"'", L"`", L",", L".", L"/", L"Caps Lock"
    });
    if (key >= 40 && key <= 57) return common[key - 40];
    constexpr auto navigation = std::to_array<const wchar_t*>({
        L"Print Screen", L"Scroll Lock", L"Pause", L"Insert", L"Home", L"Page Up", L"Delete", L"End", L"Page Down",
        L"方向键 →", L"方向键 ←", L"方向键 ↓", L"方向键 ↑", L"Num Lock", L"小键盘 /", L"小键盘 *", L"小键盘 -",
        L"小键盘 +", L"小键盘 Enter", L"小键盘 1", L"小键盘 2", L"小键盘 3", L"小键盘 4", L"小键盘 5",
        L"小键盘 6", L"小键盘 7", L"小键盘 8", L"小键盘 9", L"小键盘 0", L"小键盘 .", L"非美式 \\",
        L"菜单键", L"电源键", L"小键盘 ="
    });
    if (key >= 70 && key <= 103) return navigation[key - 70];
    return L"HID 键码 " + std::to_wstring(key);
}

std::wstring action_name(const std::optional<Action>& action) {
    if (!action) return L"现有绑定（不支持编辑）";
    const auto& a = *action;
    switch (a.kind) {
    case ActionKind::mouse: {
        constexpr auto mouse = std::to_array<const wchar_t*>({L"左键点击", L"右键点击", L"中键点击", L"后退", L"前进"});
        return a.value <= mouse.size() ? mouse[a.value - 1] : L"鼠标按键 " + std::to_wstring(a.value);
    }
    case ActionKind::key: {
        std::wstring name;
        for (unsigned i = 0; i < modifier_names.size(); ++i)
            if (a.modifiers & (1u << i)) name += std::wstring(modifier_names[i]) + L" + ";
        return name + key_name(a.value);
    }
    case ActionKind::media:
        switch (a.value) {
        case 181: return L"下一曲";
        case 182: return L"上一曲";
        case 183: return L"停止播放";
        case 205: return L"播放 / 暂停";
        case 226: return L"静音";
        case 233: return L"音量增加";
        case 234: return L"音量减少";
        }
        break;
    case ActionKind::special: {
        constexpr auto special = std::to_array<const wchar_t*>({
            L"向左滚动", L"向右滚动", L"提高 DPI", L"降低 DPI", L"循环 DPI", L"恢复默认 DPI", L"DPI Shift",
            L"下一配置", L"上一配置", L"循环配置"
        });
        return special.at(a.value - 1);
    }
    case ActionKind::disabled: return L"禁用";
    }
    return L"现有绑定（不支持编辑）";
}

std::wstring format_rate(unsigned rate) { return rate ? std::to_wstring(rate) + L" Hz" : L"未报告"; }

void put(HWND child, const std::wstring& text) {
    std::wstring prior(static_cast<std::size_t>(GetWindowTextLengthW(child)) + 1, L'\0');
    prior.resize(static_cast<std::size_t>(GetWindowTextW(child, prior.data(), static_cast<int>(prior.size()))));
    if (text != prior) SetWindowTextW(child, text.c_str());
}

int selection(HWND child) { return static_cast<int>(SendMessageW(child, CB_GETCURSEL, 0, 0)); }
/** 只在选项变化时重建原生列表，保留键盘浏览时的下拉状态。 */
void combo(HWND child, const std::vector<std::wstring>& items, int selected) {
    bool changed = static_cast<std::size_t>(SendMessageW(child, CB_GETCOUNT, 0, 0)) != items.size();
    for (std::size_t i = 0; !changed && i < items.size(); ++i) {
        const auto count = SendMessageW(child, CB_GETLBTEXTLEN, i, 0);
        if (count != static_cast<LRESULT>(items[i].size())) { changed = true; break; }
        std::wstring prior(static_cast<std::size_t>(count) + 1, L'\0');
        SendMessageW(child, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(prior.data()));
        prior.resize(static_cast<std::size_t>(count));
        changed = prior != items[i];
    }
    if (changed) {
        SendMessageW(child, CB_RESETCONTENT, 0, 0);
        for (const auto& item : items) SendMessageW(child, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
    }
    if (selection(child) != selected) SendMessageW(child, CB_SETCURSEL, static_cast<WPARAM>(selected), 0);
}

std::wstring connection_name(Connection kind) { return kind == Connection::wired ? L"USB 有线" : L"LIGHTSPEED 接收器"; }

/**
 * 低 DPI 区段占用更长的标尺空间，便于拖动常用档位。正逆变换共用同一个分段点，
 * 逆变换返回连续值，调用方再按设备能力吸附到可保存的 DPI。
 */
struct DpiAxis {
    double low, high, pivot;
    int left, right;
    double middle() const { return left + (right - left) * 0.66; }
    int to_x(double value) const {
        if (high == low || left >= right) return left;
        value = std::clamp(value, low, high);
        if (value <= pivot) return static_cast<int>(std::lround(left + (middle() - left) * (value - low) / (pivot - low)));
        return static_cast<int>(std::lround(middle() + (right - middle()) * (value - pivot) / (high - pivot)));
    }
    double to_dpi(int x) const {
        if (high == low || left >= right) return low;
        x = std::clamp(x, left, right);
        if (x <= middle()) return low + (pivot - low) * (x - left) / (middle() - left);
        return pivot + (high - pivot) * (x - middle()) / (right - middle());
    }
};

/** 标尺前段保留更高分辨率供常用 DPI 编辑。输入映射是绘制坐标的逆变换。 */
std::optional<DpiAxis> axis(const Window& app, HWND hwnd) {
    if (!app.draft) return {};
    const auto& values = app.base->snapshot.caps.dpi_values;
    if (values.empty()) return {};
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    RECT rect{};
    GetClientRect(hwnd, &rect);
    // 将标尺较多空间留给常用的低 DPI 区间，拖动和绘制使用同一坐标变换。
    const auto pivot = *low < 4000 && *high > 4000 ? 4000.0 : *low + (*high - *low) / 3.0;
    return DpiAxis{double(*low), double(*high), pivot, app.scale(36), int(rect.right) - app.scale(36)};
}

int track_baseline(const Window& app, HWND hwnd) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    // 轴下方预留独立的刻度文字区，避免字体或窗口缩放时裁掉数字。
    return static_cast<int>(rect.bottom) - app.scale(24);
}

struct DpiMarker { unsigned slot; int x; RECT label; };

/** 相邻或重叠的点保持在同一刻度线上，文字分三行避让，点击文字也能选择档位。 */
std::vector<DpiMarker> dpi_markers(const Window& app, HWND hwnd, const DpiAxis& track) {
    std::vector<DpiMarker> markers;
    for (unsigned i = 0; i < app.draft->dpi.values.size(); ++i)
        if (const auto value = app.draft->dpi.values[i]) markers.push_back({i, track.to_x(value), {}});
    std::stable_sort(markers.begin(), markers.end(), [](auto a, auto b) { return a.x < b.x; });
    std::array<LONG, 3> next_left{};
    RECT bounds{};
    GetClientRect(hwnd, &bounds);
    const auto width = app.scale(74), height = app.scale(18);
    for (auto& marker : markers) {
        const LONG left = std::clamp<LONG>(marker.x - width / 2, 0, std::max(0L, bounds.right - width));
        auto row = std::find_if(next_left.begin(), next_left.end(), [left](auto end) { return end <= left; });
        if (row == next_left.end()) row = std::min_element(next_left.begin(), next_left.end());
        const auto top = static_cast<LONG>(row - next_left.begin()) * height;
        marker.label = {std::max(left, *row), top, std::max(left, *row) + width, top + height};
        *row = marker.label.right;
    }
    next_left.fill(bounds.right);
    for (auto it = markers.rbegin(); it != markers.rend(); ++it) {
        auto& label = it->label;
        auto& edge = next_left.at(static_cast<std::size_t>(label.top / height));
        if (label.right > edge) OffsetRect(&label, edge - label.right, 0);
        edge = label.left;
    }
    return markers;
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

/** 只替换组合框收起时的绘制，仍使用系统的列表、键盘导航和辅助功能。 */
LRESULT CALLBACK combo_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    if (message == WM_PAINT) {
        auto& app = *reinterpret_cast<Window*>(context);
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        DRAWITEMSTRUCT item{};
        item.CtlType = ODT_COMBOBOX;
        item.CtlID = static_cast<UINT>(GetDlgCtrlID(hwnd));
        item.itemID = static_cast<UINT>(selection(hwnd));
        item.itemState = GetFocus() == hwnd ? ODS_FOCUS : 0;
        item.hwndItem = hwnd;
        item.hDC = dc;
        item.rcItem = rect;
        item.rcItem.right -= app.scale(23);
        app.draw_item(item, app.color);
        const bool enabled = IsWindowEnabled(hwnd) != FALSE;
        fill(dc, {item.rcItem.right, rect.top, rect.right, rect.bottom}, enabled ? app.color.field : app.color.panel);
        SetDCBrushColor(dc, item.itemState & ODS_FOCUS ? app.color.accent : app.color.border);
        FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        const auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
        const int x = rect.right - app.scale(12), y = rect.bottom / 2;
        line(dc, x - app.scale(5), y - app.scale(2), x, y + app.scale(3), app.color.secondary);
        line(dc, x, y + app.scale(3), x + app.scale(6), y - app.scale(3), app.color.secondary);
        SelectObject(dc, old_pen);
        EndPaint(hwnd, &paint);
        return 0;
    }
    return DefSubclassProc(hwnd, message, w, l);
}

/** 先由原生 EDIT 处理鼠标定位和选区，再预览所点的档位。 */
LRESULT CALLBACK dpi_edit_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    const auto result = DefSubclassProc(hwnd, message, w, l);
    if (message == WM_LBUTTONDOWN) {
        auto& app = *reinterpret_cast<Window*>(context);
        const auto index = static_cast<unsigned>(GetDlgCtrlID(hwnd) - dpi_value_first);
        if (app.can_edit_dpi() && app.dpi_valid[index]) app.select_dpi(index, app.draft->dpi.values[index], false);
    }
    return result;
}

/**
 * 原生静态控件分别承载 DPI 标尺、实物图和数值外框。数值输入仍由独立 EDIT 处理。
 * DPI 拖动期间捕获鼠标并对横坐标限界，离开标尺也可继续调整。捕获丢失时清除拖动状态。
 */
LRESULT CALLBACK canvas_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR kind, DWORD_PTR context) {
    auto& app = *reinterpret_cast<Window*>(context);
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        auto dc = BeginPaint(hwnd, &paint);
        if (kind == 1) app.paint_marker_track(hwnd, dc);
        else if (kind == 2) app.paint_mouse(hwnd, dc);
        else if (kind == 8) app.paint_battery(hwnd, dc);
        else {
            RECT rect{};
            GetClientRect(hwnd, &rect);
            const auto edit = app.control(dpi_value_first + static_cast<int>(kind - 3));
            fill(dc, rect, app.color.field);
            SetDCBrushColor(dc, GetFocus() == edit ? app.color.accent : app.color.border);
            FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_LBUTTONDOWN && kind == 2) {
        app.hit_mouse(hwnd, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        return 0;
    }
    if (message == WM_LBUTTONDOWN && kind >= 3 && kind < 8) {
        const auto edit = app.control(dpi_value_first + static_cast<int>(kind - 3));
        if (IsWindowEnabled(edit)) SetFocus(edit);
        return 0;
    }
    if (kind == 1 && app.draft) {
        if (message == WM_LBUTTONDOWN && app.can_edit_dpi()) {
            if (const auto track = axis(app, hwnd)) {
                const POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                const auto markers = dpi_markers(app, hwnd, *track);
                const DpiMarker* hit = nullptr;
                auto best = app.scale(13);
                for (const auto& marker : markers) {
                    if (PtInRect(&marker.label, point)) {
                        hit = &marker;
                        break;
                    }
                    const auto distance = std::abs(static_cast<int>(point.x) - marker.x);
                    if (std::abs(point.y - track_baseline(app, hwnd)) <= app.scale(9) &&
                        (distance < best || (distance == best && marker.slot == app.marker))) {
                        hit = &marker;
                        best = distance;
                    }
                }
                if (hit) {
                    app.dragging = static_cast<int>(hit->slot);
                    app.drag_offset = static_cast<int>(point.x) - hit->x;
                    app.drag_origin = static_cast<int>(point.x);
                    SetCapture(hwnd);
                    app.select_dpi(hit->slot, app.draft->dpi.values[hit->slot]);
                    SetFocus(app.control(dpi_value_first + static_cast<int>(hit->slot)));
                }
            }
            return 0;
        }
        if ((message == WM_MOUSEMOVE || message == WM_LBUTTONUP) && app.dragging >= 0) {
            const auto x = GET_X_LPARAM(l);
            if (x != app.drag_origin) {
                if (const auto track = axis(app, hwnd)) {
                    const auto slot = static_cast<unsigned>(app.dragging);
                    const auto value = snap_dpi(app.base->snapshot.caps, track->to_dpi(x - app.drag_offset));
                    if (value != app.draft->dpi.values[slot]) app.select_dpi(slot, value);
                }
                app.drag_origin = x;
            }
            if (message == WM_LBUTTONUP) ReleaseCapture();
            return 0;
        }
        if (message == WM_CAPTURECHANGED) app.dragging = -1;
    }
    return DefSubclassProc(hwnd, message, w, l);
}

std::uint16_t parse_dpi(const std::wstring& text) {
    if (text.empty() || text.size() > 5 || text.find_first_not_of(L"0123456789") != std::wstring::npos) return 0;
    const auto value = std::wcstoul(text.c_str(), nullptr, 10);
    return value <= 65535 ? static_cast<std::uint16_t>(value) : 0;
}
}

/** 默认使用深色主题；系统开启高对比度时改用系统颜色并同步标题栏。 */
void Window::theme() {
    HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
    const auto high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                              (contrast.dwFlags & HCF_HIGHCONTRASTON);
    if (high_contrast) {
        const auto window = GetSysColor(COLOR_WINDOW);
        const auto text = GetSysColor(COLOR_WINDOWTEXT);
        color = {window, window, window, window, text, text, text, text, window, text, text};
    } else {
        color = {RGB(19, 23, 29), RGB(27, 33, 42), RGB(20, 27, 36), RGB(35, 42, 53), RGB(72, 85, 101), RGB(234, 241, 248),
                 RGB(174, 188, 204), RGB(112, 218, 237), RGB(27, 64, 78), RGB(255, 202, 130), RGB(143, 224, 184)};
    }
    const BOOL dark = !high_contrast;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    if (bg_brush) DeleteObject(bg_brush);
    if (panel_brush) DeleteObject(panel_brush);
    if (field_brush) DeleteObject(field_brush);
    bg_brush = CreateSolidBrush(color.bg);
    panel_brush = CreateSolidBrush(color.panel);
    field_brush = CreateSolidBrush(color.field);
}

void Window::create_view() {
    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id = 0) {
        auto child = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (id) controls.at(static_cast<std::size_t>(id)) = child;
        fonts.push_back(child);
        return child;
    };
    auto label = [&](const wchar_t* text) { return make(L"STATIC", text, SS_LEFT | SS_NOPREFIX); };
    auto button = [&](int id, const wchar_t* text) { return make(L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW, id); };
    auto dropdown = [&](int id) {
        auto child = make(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS, id);
        SetWindowSubclass(child, combo_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        return child;
    };
    title = label(L"LG Hub Lite");
    summary = label(L"");
    battery = make(L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE | SS_NOPREFIX);
    battery_icon = make(L"STATIC", L"", 0);
    SetWindowSubclass(battery_icon, canvas_proc, 8, reinterpret_cast<DWORD_PTR>(this));
    dropdown(device_id);
    dropdown(profile_id);
    button(activate_id, L"设为生效配置");
    button(evidence_id, L"选取验收文件夹");
    button(dpi_tab, L"DPI 设置");
    button(mapping_tab, L"按键映射");
    button(rate_tab, L"回报率");
    page_title = label(L"");
    page_hint = label(L"");

    dpi_track = make(L"STATIC", L"", SS_NOTIFY);
    SetWindowSubclass(dpi_track, canvas_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (unsigned i = 0; i < 5; ++i) {
        dpi_labels[i] = label(L"");
        dpi_fields[i] = make(L"STATIC", L"", SS_NOTIFY | WS_CLIPSIBLINGS);
        SetWindowSubclass(dpi_fields[i], canvas_proc, 3 + i, reinterpret_cast<DWORD_PTR>(this));
        auto edit = make(L"EDIT", L"", WS_TABSTOP | WS_CLIPSIBLINGS | ES_CENTER | ES_NUMBER | ES_AUTOHSCROLL,
                         dpi_value_first + static_cast<int>(i));
        SendMessageW(edit, EM_SETLIMITTEXT, 5, 0);
        SetWindowSubclass(edit, dpi_edit_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        button(dpi_enable_first + static_cast<int>(i), L"");
    }
    dropdown(default_id);
    dropdown(shift_id);

    mouse_body = make(L"STATIC", L"", SS_NOTIFY | WS_CLIPSIBLINGS);
    SetWindowSubclass(mouse_body, canvas_proc, 2, reinterpret_cast<DWORD_PTR>(this));
    button(top_view_id, L"俯视图");
    button(side_view_id, L"左侧视图");
    for (unsigned i = 0; i < diagram_labels.size(); ++i)
        button(diagram_first + static_cast<int>(i), diagram_labels[i]);
    dropdown(slot_id);
    mapping_current = label(L"");
    mapping_preview = label(L"");
    dropdown(action_id);
    modifier_label = label(L"");
    for (unsigned i = 0; i < modifier_names.size(); ++i)
        button(modifier_first + static_cast<int>(i), modifier_names[i]);

    rate_current = label(L"");
    for (unsigned i = 0; i < 6; ++i) button(rate_first + static_cast<int>(i), L"");
    message = label(L"");
    button(reload_id, L"重新读取");
    button(discard_id, L"放弃草稿");
    button(restore_id, L"恢复备份");
    button(save_id, L"保存到鼠标");
    // 所有可交互控件创建后，再将画布移到底层。背景不能拦截 EDIT 或实物图标注的鼠标命中。
    for (const auto field : dpi_fields)
        SetWindowPos(field, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(mouse_body, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    set_fonts();
    layout_view();
    render();
}

/** 按显示器缩放重建字体和下拉项高度，控件切换到新字体后再释放旧对象。 */
void Window::set_fonts() {
    auto make_font = [&](int size, int weight) {
        return CreateFontW(-scale(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    };
    const auto normal = make_font(15, FW_NORMAL);
    const auto large = make_font(28, FW_SEMIBOLD);
    const auto heading = make_font(18, FW_SEMIBOLD);
    for (auto child : fonts) {
        auto font = child == title ? large : child == page_title || child == battery ? heading : normal;
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (const auto id : {device_id, profile_id, default_id, shift_id, slot_id, action_id}) {
        SendMessageW(control(id), CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scale(27));
        SendMessageW(control(id), CB_SETITEMHEIGHT, 0, scale(27));
    }
    for (auto font : {normal_font, title_font, heading_font}) if (font) DeleteObject(font);
    normal_font = normal;
    title_font = large;
    heading_font = heading;
}

/**
 * 布局坐标使用 96 DPI 的逻辑像素，实际子窗口位置按当前显示器缩放。
 * 内容区随可用高度调整间距，底部状态和操作区固定。数值框保留原生单行 EDIT，
 * 外框与文本行分开布局，避免单行 EDIT 在较高的输入框里贴顶。
 */
void Window::layout_view() {
    if (!title) return;
    RECT rect{};
    GetClientRect(hwnd, &rect);
    const int width = MulDiv(rect.right, 96, static_cast<int>(dpi));
    const int height = MulDiv(rect.bottom, 96, static_cast<int>(dpi));
    auto position = [&](HWND child, int x, int y, int w, int h, bool footer = false, bool grow = false) {
        const auto top = footer ? y : content_y(y, height);
        const auto size = footer || (height >= min_client_height && !grow) ? h : std::max(content_y(h, height), 19);
        MoveWindow(child, scale(x), scale(top), scale(std::max(w, 1)), scale(size), TRUE);
    };
    auto move = [&](int id, int x, int y, int w, int h = 32) { position(control(id), x, y, w, h); };
    constexpr int outer = 30, inner = 54;
    const int content_width = width - 2 * inner;
    position(title, outer, 14, width - 2 * outer - 140, 37);
    position(battery, width - outer - 152, 13, 122, 36);
    position(battery_icon, width - outer - 19, 16, 19, 30);
    position(summary, outer, 54, width - 2 * outer, 26);
    move(device_id, outer, 87, width - 544, 225);
    move(profile_id, width - 500, 87, 149, 215);
    move(activate_id, width - 337, 87, 134);
    move(evidence_id, width - 189, 87, 159);
    const int tab_width = width - 2 * outer - 2 * 10;
    for (int i = 0; i < 3; ++i)
        move(dpi_tab + i, outer + i * 10 + tab_width * i / 3, 128, tab_width * (i + 1) / 3 - tab_width * i / 3, 34);
    position(page_title, inner, 183, content_width, 28);
    position(page_hint, inner, 212, content_width, 25);

    position(dpi_track, inner, 241, content_width, 86, false, true);
    const int field_width = content_width / 5;
    auto dc = GetDC(hwnd);
    const auto old_font = SelectObject(dc, normal_font);
    TEXTMETRICW metric{};
    GetTextMetricsW(dc, &metric);
    SelectObject(dc, old_font);
    ReleaseDC(hwnd, dc);
    const auto edit_height = static_cast<int>(metric.tmHeight) + scale(2);
    constexpr int fields_y = 369;
    for (int i = 0; i < 5; ++i) {
        const int x = inner + i * field_width;
        position(dpi_labels[static_cast<std::size_t>(i)], x, 345, field_width - 12, 20);
        const int box_width = field_width - 70;
        position(dpi_fields[static_cast<std::size_t>(i)], x, fields_y, box_width, 34);
        RECT box{};
        GetClientRect(dpi_fields[static_cast<std::size_t>(i)], &box);
        // 单行 Win32 EDIT 自身贴顶。外框单独绘制，保留原生光标及选区并居中文本行。
        MoveWindow(control(dpi_value_first + i), scale(x + 4), scale(content_y(fields_y, height)) +
                   std::max(0, (static_cast<int>(box.bottom) - edit_height) / 2),
                   scale(std::max(1, box_width - 8)), edit_height, TRUE);
        move(dpi_enable_first + i, x + field_width - 65, fields_y, 54, 34);
    }
    const int combo_width = (content_width - 12) / 2;
    move(default_id, inner, 414, combo_width, 195);
    move(shift_id, inner + combo_width + 12, 414, content_width - combo_width - 12, 195);

    const int diagram_width = std::clamp(content_width / 2 - 12, 270, 418);
    position(mouse_body, inner, 240, diagram_width, 153, false, true);
    move(top_view_id, inner + diagram_width / 2 - 104, 400, 96, 28);
    move(side_view_id, inner + diagram_width / 2 + 8, 400, 96, 28);
    layout_mouse();
    const int editor_x = inner + diagram_width + 30, editor_width = width - editor_x - inner;
    move(slot_id, editor_x, 242, editor_width, 250);
    position(mapping_current, editor_x, 275, editor_width, 20);
    position(mapping_preview, editor_x, 296, editor_width, 21);
    move(action_id, editor_x, 320, editor_width, 250);
    position(modifier_label, editor_x, 355, editor_width, 20);
    for (int i = 0; i < 8; ++i) {
        const int cell = editor_width / 4;
        move(modifier_first + i, editor_x + (i % 4) * cell, 376 + (i / 4) * 26, cell - 6, 23);
    }

    position(rate_current, inner, 252, content_width, 28);
    layout_rates();
    position(message, outer, height - 99, width - 2 * outer, 48, true);
    position(control(reload_id), outer, height - 44, 119, 32, true);
    position(control(discard_id), outer + 134, height - 44, 119, 32, true);
    position(control(restore_id), width - outer - 285, height - 44, 134, 32, true);
    position(control(save_id), width - outer - 136, height - 44, 136, 32, true);
    // 标尺横坐标会随宽度变化，系统只重绘新增区域会残留旧刻度。
    InvalidateRect(dpi_track, nullptr, FALSE);
    InvalidateRect(mouse_body, nullptr, FALSE);
    InvalidateRect(hwnd, nullptr, TRUE);
}

/** 按实际可用档位数等分回报率行，重新读取不同能力的设备时同步更新宽度。 */
void Window::layout_rates() {
    const int count = static_cast<int>(rates.size());
    if (!count) return;
    RECT rect{};
    GetClientRect(hwnd, &rect);
    const int width = MulDiv(rect.right, 96, static_cast<int>(dpi));
    const int height = MulDiv(rect.bottom, 96, static_cast<int>(dpi));
    constexpr int inner = 54, gap = 10;
    const int total = width - 2 * inner - gap * (count - 1);
    for (int i = 0; i < count; ++i) {
        const int left = inner + gap * i + total * i / count;
        const int right = inner + gap * i + total * (i + 1) / count;
        MoveWindow(control(rate_first + i), scale(left), scale(content_y(293, height)), scale(right) - scale(left),
                   scale(height >= 538 ? 43 : std::max(content_y(43, height), 19)), TRUE);
    }
}

/** 原生标签按钮与实物画布同坐标，键盘用户可通过标签或右侧列表选择相同实体键。 */
void Window::layout_mouse() {
    RECT area{};
    GetClientRect(mouse_body, &area);
    POINT origin{};
    MapWindowPoints(mouse_body, hwnd, &origin, 1);
    for (const auto& item : callouts(mouse_view)) {
        const auto a = diagram_point({item.label.left, item.label.top}, area);
        const auto b = diagram_point({item.label.right, item.label.bottom}, area);
        MoveWindow(control(diagram_first + static_cast<int>(item.slot)), origin.x + a.x, origin.y + a.y,
                   b.x - a.x, b.y - a.y, TRUE);
    }
    InvalidateRect(mouse_body, nullptr, FALSE);
}

/** 在状态区同时呈现操作结果、草稿提示和阻止写入的校验原因。 */
void Window::render_status() {
    if (!message) return;
    auto text = status;
    status_warning = tone == Tone::warning;
    if (!busy || preview_job) {
        const auto validation = validation_issue();
        const auto restriction = access_issue();
        status_warning |= !validation.empty() || (base && (!matches_latest() || conflicting));
        if (dirty()) {
            text += L"  •  有未保存的修改";
            if (base && (sector != base->snapshot.active_sector || base->snapshot.mode != 1))
                text += L"，保存将启用配置 " + std::to_wstring(sector);
        }
        if (!validation.empty() || !restriction.empty()) text += L"\r\n" + (validation.empty() ? restriction : validation);
    }
    put(message, text);
    InvalidateRect(message, nullptr, TRUE);
}

/**
 * 运行读数来自最新有效快照，编辑控件显示草稿，动作列表以验收证据和设备能力为界。
 * 更新原生控件也可能触发编辑通知，rendering 在刷新期间阻断这些通知进入草稿。
 */
void Window::render() {
    if (!title) return;
    rendering = true;
    const auto issue = access_issue();
    const bool local = !busy && draft && matches_latest();
    const bool editable = local && backend.writes_enabled();
    const bool show_dpi = page == Page::dpi, show_mapping = page == Page::mapping, show_rate = page == Page::rate;
    auto enable = [&](int id, bool on) { EnableWindow(control(id), on); };
    auto visibility = [](HWND child, bool visible) { ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE); };
    auto show = [&](int id, bool visible) { visibility(control(id), visible); };
    const auto* live = fresh && selected ? &devices.at(*selected).snapshot : nullptr;
    std::wstring info;
    if (live) {
        const auto profile = live->mode == 1 && live->active_sector ? L"生效配置 " + std::to_wstring(live->active_sector) :
                             live->mode == 2 ? L"主机模式" : L"板载状态未报告";
        const auto current = live_preview ? live_preview->value : live->current_dpi;
        const auto dpi_info = unverified_preview ? L"DPI 待核实" : current ?
            (live_preview ? L"预览 " : L"") + std::to_wstring(current) + L" DPI" : L"DPI 未报告";
        info = L"已连接 · " + connection_name(live->connection) + L"   |   " + profile +
               L"   |   " + dpi_info +
               L"   |   " + format_rate(live->rate_ms ? 1000u / live->rate_ms : 0);
    } else info = busy ? L"正在读取连接状态" : base ? L"连接或运行状态待核实" : L"鼠标未连接";
    put(summary, info);
    visibility(battery, live != nullptr);
    visibility(battery_icon, live != nullptr);
    if (live) {
        const auto& charge = devices.at(*selected).battery;
        put(battery, charge ? std::to_wstring(charge->percent) + (charge->charging ? L"% 充电中" : L"%") : L"电量 —");
        InvalidateRect(battery_icon, nullptr, FALSE);
    }
    std::vector<std::wstring> device_names, profile_names;
    for (std::size_t i = 0; i < devices.size(); ++i)
        device_names.push_back(L"G502 X LIGHTSPEED · " + connection_name(devices[i].snapshot.connection) +
                               (devices.size() > 1 ? L" (" + std::to_wstring(i + 1) + L")" : L""));
    if (device_names.empty()) device_names.emplace_back(L"无可用设备");
    combo(control(device_id), device_names, selected ? static_cast<int>(*selected) : devices.empty() ? 0 : -1);
    for (auto p : profiles) profile_names.push_back(L"编辑配置 " + std::to_wstring(p));
    if (draft && issue.empty()) {
        if (unused_profile()) profile_names.emplace_back(L"新增配置…");
        if (profiles.size() > 1) profile_names.emplace_back(L"删除配置…");
    }
    const auto selected_profile = std::find(profiles.begin(), profiles.end(), sector);
    combo(control(profile_id), profile_names, selected_profile == profiles.end() ? -1 : static_cast<int>(selected_profile - profiles.begin()));
    enable(device_id, !busy && !devices.empty());
    enable(profile_id, !busy && profile_names.size() > 1 && matches_latest());
    enable(evidence_id, !busy && backend.writes_enabled());
    put(control(evidence_id), evidence && issue.empty() ? L"更换验收文件夹" : L"选取验收文件夹");
    put(control(activate_id), draft && draft->activate_profile ? L"取消配置切换" : L"设为生效配置");
    enable(activate_id, editable && (base->snapshot.mode != 1 || sector != base->snapshot.active_sector));

    put(page_title, show_dpi ? L"DPI 速度" : show_mapping ? L"普通层按键映射" : L"回报率");
    if (show_dpi) {
        std::wstring hint = live_preview && !unverified_preview ? L"下划线标出正在试用的档位。保存后应用选中的档位。" :
                            L"点击刻度圆点或数值框试用档位。拖动圆点或输入数值可调整 DPI。";
        if (draft && base->snapshot.caps.dpi_values.empty()) hint = L"设备没有报告可用的 DPI 能力。";
        else if (!draft) hint = L"读取有效的板载配置后显示 DPI 档位。";
        else if (preview_blocked) hint = L"实时试用暂不可用。重新读取后可再试。";
        put(page_hint, hint);
    } else if (show_mapping) {
        put(page_hint, draft ? L"选择实体按键查看当前绑定。草稿修改会在保存后生效。" : L"读取有效的板载配置后显示按键绑定。");
    } else put(page_hint, L"高回报率可能增加系统处理鼠标输入的开销。");

    visibility(dpi_track, show_dpi && draft);
    dpi_slots.clear();
    std::vector<std::wstring> defaults, shifts;
    int selected_default = -1, selected_shift = -1;
    const auto applied = applied_dpi_slot();
    const bool can_dpi = can_edit_dpi();
    for (unsigned i = 0; i < 5; ++i) {
        const auto edit_id = dpi_value_first + static_cast<int>(i), toggle_id = dpi_enable_first + static_cast<int>(i);
        const auto visible = show_dpi && draft.has_value();
        visibility(dpi_labels[i], visible);
        visibility(dpi_fields[i], visible);
        show(edit_id, visible);
        show(toggle_id, visible);
        if (!draft || !show_dpi) continue;
        const bool enabled = draft->dpi.values[i] != 0;
        const auto index = std::to_wstring(i + 1);
        put(dpi_labels[i], L"第 " + index + L" 档" + (!dpi_valid[i] ? L" · 无效" :
            applied == i ? (live_preview ? L" · 预览" : L" · 生效") :
            draft->active_dpi == i ? L" · 待应用" : L""));
        put(control(edit_id), dpi_text[i]);
        put(control(toggle_id), enabled ? L"禁用" : L"启用");
        SendMessageW(control(edit_id), EM_SETREADONLY, !can_dpi, 0);
        enable(edit_id, enabled);
        InvalidateRect(dpi_fields[i], nullptr, FALSE);
        enable(toggle_id, can_dpi);
        if (!enabled) continue;
        const auto item = static_cast<int>(dpi_slots.size());
        const auto text = L"第" + index + L"档";
        defaults.push_back(L"默认档位 • " + text);
        shifts.push_back(L"Shift键效果 • " + text);
        dpi_slots.push_back(static_cast<std::uint8_t>(i));
        if (draft->dpi.default_index == i) selected_default = item;
        if (draft->dpi.shift_index == i) selected_shift = item;
    }
    for (auto id : {default_id, shift_id}) show(id, show_dpi && draft.has_value());
    if (show_dpi && draft) {
        combo(control(default_id), defaults, selected_default);
        combo(control(shift_id), shifts, selected_shift);
        enable(default_id, can_dpi);
        enable(shift_id, can_dpi && layout(base->snapshot).dpi_shift);
        InvalidateRect(dpi_track, nullptr, FALSE);
    }

    const bool mapping = show_mapping && draft.has_value(), diagram = mapping && known_diagram(*this);
    visibility(mouse_body, diagram);
    show(top_view_id, diagram);
    show(side_view_id, diagram);
    if (diagram) layout_mouse();
    for (unsigned i = 0; i < physical.size(); ++i) {
        const int id = diagram_first + static_cast<int>(i);
        show(id, diagram && view_for_slot(i) == mouse_view);
        if (diagram) enable(id, !busy);
    }
    for (auto child : {mapping_current, mapping_preview}) visibility(child, mapping);
    show(slot_id, mapping);
    show(action_id, mapping);
    bool modifiers = false;
    if (mapping) {
        const auto& original = draft->original.buttons;
        if (slot >= original.size()) slot = 0;
        std::vector<std::wstring> slot_names;
        for (unsigned i = 0; i < original.size(); ++i) slot_names.push_back(L"实体按键 · " + slot_name(*this, i));
        combo(control(slot_id), slot_names, static_cast<int>(slot));
        enable(slot_id, !busy);
        const bool writable = editable && slot != 0 && evidence_matches() &&
            std::find(evidence->verified_buttons.begin(), evidence->verified_buttons.end(), slot) != evidence->verified_buttons.end();
        const auto change = draft->buttons.find(slot);
        const auto pending = change == draft->buttons.end() ? original.at(slot) : std::optional<Action>(change->second);
        put(mapping_current, L"设备绑定 · " + action_name(original.at(slot)));
        put(mapping_preview, slot == 0 ? L"原左键受保护" : change != draft->buttons.end() ?
            L"草稿绑定 · " + action_name(pending) : L"草稿绑定 · 保留设备绑定");
        actions.clear();
        std::vector<std::wstring> labels{L"保留设备原绑定"};
        if (writable) {
            for (const auto& action : evidence->verified_actions) {
                if (!encodable_action(action) || (action.kind == ActionKind::special && action.value == 7 && !layout(base->snapshot).dpi_shift) ||
                    (action.kind == ActionKind::key && evidence->native_keyboard_verified) ||
                    std::find(actions.begin(), actions.end(), action) != actions.end()) continue;
                actions.push_back(action);
            }
            if (evidence->native_keyboard_verified)
                for (std::uint16_t key = 4; key <= 164; ++key) actions.push_back({ActionKind::key, key});
            for (const auto& action : actions) {
                const auto category = action.kind == ActionKind::mouse ?
                    L"鼠标 · " : action.kind == ActionKind::media ? L"媒体 · " : action.kind == ActionKind::special ? L"设备 · " : L"";
                labels.push_back(category + action_name(action) + (action.kind == ActionKind::key ? L" · 键盘" : L""));
            }
        }
        int selected_action = 0;
        if (change != draft->buttons.end()) {
            auto lookup = change->second;
            if (lookup.kind == ActionKind::key && evidence && evidence->native_keyboard_verified) lookup.modifiers = 0;
            const auto it = std::find(actions.begin(), actions.end(), lookup);
            if (it != actions.end()) selected_action = static_cast<int>(it - actions.begin()) + 1;
        }
        combo(control(action_id), labels, selected_action);
        enable(action_id, writable);
        modifiers = writable && pending && pending->kind == ActionKind::key && evidence->native_keyboard_verified;
        put(modifier_label, L"快捷键修饰键");
        for (unsigned i = 0; modifiers && i < modifier_names.size(); ++i) {
            const int id = modifier_first + static_cast<int>(i);
            put(control(id), (pending->modifiers & (1u << i) ? L"✓ " : L"") + std::wstring(modifier_names[i]));
            enable(id, true);
        }
    }
    visibility(modifier_label, modifiers);
    for (int i = 0; i < 8; ++i) show(modifier_first + i, modifiers);

    auto supported = base ? supported_rates(base->snapshot.caps) : std::vector<unsigned>{};
    if (supported != rates) {
        rates = std::move(supported);
        layout_rates();
    }
    visibility(rate_current, show_rate);
    put(rate_current, draft ? L"配置 " + std::to_wstring(sector) + L" 的回报率   " + format_rate(draft->rate_hz) +
        (draft->rate_hz != draft->original.rate_hz ? L"（草稿，设备值 " + format_rate(draft->original.rate_hz) + L"）" : L"") :
        L"读取有效的板载配置后显示可用回报率。");
    for (int i = 0; i < 6; ++i) {
        const auto index = static_cast<std::size_t>(i);
        show(rate_first + i, show_rate && draft && index < rates.size());
        enable(rate_first + i, editable && index < rates.size());
        if (index < rates.size()) put(control(rate_first + i), format_rate(rates[index]));
    }
    const bool can_finish = (!busy || preview_job) && !after_preview;
    enable(reload_id, can_finish);
    enable(discard_id, can_finish && (dirty() || live_preview || unverified_preview));
    enable(restore_id, !busy && sector && (draft || damaged) && issue.empty());
    enable(save_id, can_finish && draft && base && backend.writes_enabled() && issue.empty() && dirty() && validation_issue().empty());
    render_status();
    for (auto child : controls)
        if (child && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) InvalidateRect(child, nullptr, FALSE);
    rendering = false;
}

/** 板载写入来自显式保存或恢复。数值输入和标尺共用同一个待应用档位。 */
void Window::input(int id, int notification) {
    if (rendering || modal || id < device_id || id >= static_cast<int>(controls.size()) ||
        !control(id) || !IsWindowEnabled(control(id))) return;
    if (id >= dpi_tab && id <= rate_tab && notification == BN_CLICKED) {
        page = static_cast<Page>(id - dpi_tab);
        render();
        return;
    }
    if (notification == BN_CLICKED) {
        switch (id) {
        case reload_id: read(); return;
        case evidence_id: choose_evidence(); return;
        case save_id: save(); return;
        case restore_id: restore(); return;
        case discard_id: discard(); return;
        }
    }
    if (notification == CBN_SELCHANGE && id == device_id) {
        const auto index = selection(control(id));
        if (index >= 0 && selected != static_cast<std::size_t>(index) &&
            abandon(L"切换设备需要放弃当前草稿。")) {
            auto change = [this, index] {
                adopt(static_cast<std::size_t>(index));
                if (fresh) status_text(L"已选择设备。");
                render();
            };
            if (!stop_preview(change)) change();
        }
        render();
        return;
    }
    if (id == profile_id && notification == CBN_SELENDOK) {
        const auto index = selection(control(id));
        if (index < 0) return;
        const auto pos = static_cast<std::size_t>(index);
        if (pos >= profiles.size()) {
            change_profile(pos == profiles.size() && unused_profile().has_value());
        } else if (sector != profiles[pos] && abandon(L"切换编辑配置需要放弃当前草稿。")) {
            auto change = [this, target = profiles[pos]] {
                set_profile(target);
                if (fresh) status_text(L"已选择板载配置。");
                render();
            };
            if (!stop_preview(change)) change();
        }
        render();
        return;
    }
    if (!draft) return;
    if ((notification == EN_SETFOCUS || notification == EN_KILLFOCUS) && id >= dpi_value_first && id < dpi_value_first + 5) {
        const auto field = static_cast<unsigned>(id - dpi_value_first);
        if (notification == EN_SETFOCUS && dpi_valid[field])
            select_dpi(field, draft->dpi.values[field], false);
        InvalidateRect(dpi_fields[field], nullptr, FALSE);
        return;
    }
    if (notification == EN_CHANGE && id >= dpi_value_first && id < dpi_value_first + 5) {
        if (GetWindowLongPtrW(control(id), GWL_STYLE) & ES_READONLY) return;
        const auto index = static_cast<std::size_t>(id - dpi_value_first);
        wchar_t buffer[6]{};
        GetWindowTextW(control(id), buffer, static_cast<int>(std::size(buffer)));
        dpi_text[index] = buffer;
        const auto value = parse_dpi(dpi_text[index]);
        dpi_valid[index] = value && supports_dpi(base->snapshot.caps, value);
        if (dpi_valid[index]) {
            select_dpi(static_cast<unsigned>(index), value, false);
            return;
        }
    } else if (notification == CBN_SELCHANGE) {
        const auto index = selection(control(id));
        if (index < 0) return;
        const auto pos = static_cast<std::size_t>(index);
        if (id == default_id) draft->dpi.default_index = dpi_slots.at(pos);
        else if (id == shift_id) draft->dpi.shift_index = dpi_slots.at(pos);
        else if (id == slot_id) { slot = static_cast<unsigned>(pos); mouse_view = view_for_slot(slot); }
        else if (id == action_id) {
            std::optional<Action> action = pos ? std::optional(actions.at(pos - 1)) : std::nullopt;
            if (action && action->kind == ActionKind::key && evidence->native_keyboard_verified) {
                const auto change = draft->buttons.find(slot);
                const auto prior = change == draft->buttons.end() ? draft->original.buttons.at(slot) : std::optional(change->second);
                if (prior && prior->kind == ActionKind::key) action->modifiers = prior->modifiers;
            }
            draft->set_binding(slot, action);
        }
    } else if (notification == BN_CLICKED) {
        if (id == activate_id) draft->activate_profile = !draft->activate_profile;
        else if (id >= diagram_first && id < diagram_first + static_cast<int>(physical.size())) {
            select_mapping(static_cast<unsigned>(id - diagram_first));
            return;
        } else if (id == top_view_id || id == side_view_id) {
            mouse_view = id == top_view_id ? MouseView::top : MouseView::side;
            if (view_for_slot(slot) != mouse_view) slot = callouts(mouse_view).front().slot;
        }
        else if (id >= rate_first && id < rate_first + static_cast<int>(rates.size())) draft->rate_hz = rates.at(static_cast<std::size_t>(id - rate_first));
        else if (id >= modifier_first && id < modifier_first + 8) {
            const auto change = draft->buttons.find(slot);
            auto action = change == draft->buttons.end() ? draft->original.buttons.at(slot) : std::optional(change->second);
            if (action && action->kind == ActionKind::key) {
                action->modifiers ^= static_cast<std::uint8_t>(1u << (id - modifier_first));
                draft->set_binding(slot, action);
            }
        } else if (id >= dpi_enable_first && id < dpi_enable_first + 5) {
            const auto i = static_cast<std::size_t>(id - dpi_enable_first);
            auto& value = draft->dpi.values[i];
            if (value && (draft->dpi.default_index == i || draft->dpi.shift_index == i || draft->active_dpi == i)) {
                status_text(L"此档位仍被引用。请先更改默认、Shift 或点选另一个待应用档位。", Tone::warning);
                return;
            }
            value = value ? 0 : snap_dpi(base->snapshot.caps, draft->original.dpi.values[i] ?
                                         draft->original.dpi.values[i] : base->snapshot.current_dpi);
            dpi_text[i] = value ? std::to_wstring(value) : L"";
            dpi_valid[i] = true;
        } else return;
    } else return;
    if (tone == Tone::warning && matches_latest() && !preview_blocked) { status.clear(); tone = Tone::normal; }
    render();
}

/** 标尺与档位控件共用颜色，高对比度主题沿用系统文本色。 */
COLORREF Window::dpi_tint(unsigned index) const {
    return color.accent == color.text ? color.text : dpi_colors.at(index);
}

/** 统一绘制选中、禁用和焦点状态，同时保留原生按钮与列表的交互。 */
void Window::draw_item(const DRAWITEMSTRUCT& item, const Palette& palette) const {
    const auto dc = item.hDC;
    auto rect = item.rcItem;
    const auto id = static_cast<int>(item.CtlID);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0 || !IsWindowEnabled(item.hwndItem);
    const bool primary = id == save_id && !disabled;
    bool selected_item = (item.itemState & ODS_SELECTED) != 0;
    std::wstring label;
    if (item.CtlType == ODT_COMBOBOX) {
        if (item.itemID != static_cast<UINT>(-1)) {
            const auto size = SendMessageW(item.hwndItem, CB_GETLBTEXTLEN, item.itemID, 0);
            if (size >= 0) {
                label.resize(static_cast<std::size_t>(size) + 1);
                SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, reinterpret_cast<LPARAM>(label.data()));
                label.resize(static_cast<std::size_t>(size));
            }
        } else if (id == profile_id) label = L"无可用配置";
        else if (id == device_id) label = L"选择设备";
    } else {
        label.resize(static_cast<std::size_t>(GetWindowTextLengthW(item.hwndItem)) + 1);
        label.resize(static_cast<std::size_t>(GetWindowTextW(item.hwndItem, label.data(), static_cast<int>(label.size()))));
        selected_item |= id == dpi_tab + static_cast<int>(page) ||
            (id == top_view_id && mouse_view == MouseView::top) || (id == side_view_id && mouse_view == MouseView::side) ||
            (id >= diagram_first && id < diagram_first + static_cast<int>(physical.size()) && id == diagram_first + static_cast<int>(slot)) ||
            (draft && id >= rate_first && id < rate_first + static_cast<int>(rates.size()) &&
             rates.at(static_cast<std::size_t>(id - rate_first)) == draft->rate_hz) ||
            (id == save_id && !disabled);
    }
    fill(dc, rect, primary ? palette.accent : selected_item && !disabled ? palette.accent_bg : disabled ? palette.panel : palette.field);
    if (item.CtlType == ODT_BUTTON) {
        SetDCBrushColor(dc, selected_item && !disabled ? palette.accent : palette.border);
        FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    SetBkMode(dc, TRANSPARENT);
    const bool dpi_toggle = id >= dpi_enable_first && id < dpi_enable_first + 5 && label == L"禁用";
    SetTextColor(dc, primary ? palette.bg : dpi_toggle ? dpi_tint(static_cast<unsigned>(id - dpi_enable_first)) :
                 disabled ? palette.secondary : selected_item ? palette.accent : palette.text);
    const auto old_font = SelectObject(dc, normal_font ? normal_font : GetStockObject(DEFAULT_GUI_FONT));
    const bool left_align = item.CtlType == ODT_COMBOBOX;
    InflateRect(&rect, -scale(left_align ? 8 : 3), -scale(2));
    DrawTextW(dc, label.c_str(), -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
              (left_align ? DT_LEFT : DT_CENTER));
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) DrawFocusRect(dc, &rect);
    SelectObject(dc, old_font);
}

/** 复选框随关闭弹窗的配色绘制，并保留独立的键盘焦点标记。 */
void Window::paint_close_checkbox(HWND checkbox, HDC dc, const Palette& palette) const {
    RECT area{};
    GetClientRect(checkbox, &area);
    fill(dc, area, palette.bg);
    const bool checked = SendMessageW(checkbox, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const int size = scale(15);
    const auto top = (area.bottom - size) / 2;
    const RECT box{0, top, size, top + size};
    fill(dc, box, checked ? palette.accent_bg : palette.field);
    SetDCBrushColor(dc, checked ? palette.accent : palette.border);
    FrameRect(dc, &box, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if (checked) {
        const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
        line(dc, scale(3), top + scale(7), scale(6), top + scale(10), palette.accent);
        line(dc, scale(6), top + scale(10), scale(12), top + scale(4), palette.accent);
        SelectObject(dc, pen);
    }
    wchar_t label[64]{};
    const auto length = GetWindowTextW(checkbox, label, static_cast<int>(std::size(label)));
    const auto font = SelectObject(dc, normal_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, palette.text);
    area.left = size + scale(7);
    DrawTextW(dc, label, length, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if (GetFocus() == checkbox && !(SendMessageW(checkbox, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        SIZE text{};
        GetTextExtentPoint32W(dc, label, length, &text);
        area.right = area.left + text.cx + scale(3);
        DrawFocusRect(dc, &area);
    }
    SelectObject(dc, font);
}

/** 独立绘制档位点、分段标尺和下方刻度数字。有效档位共享设备能力定义的坐标范围。 */
void Window::paint_marker_track(HWND canvas, HDC dc) {
    RECT rect{};
    GetClientRect(canvas, &rect);
    fill(dc, rect, color.plot);
    const auto track = axis(*this, canvas);
    if (!track) return;
    auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto old_font = SelectObject(dc, normal_font);
    const int y = track_baseline(*this, canvas);
    fill(dc, {track->left, y - scale(1), track->right + 1, y + scale(2)}, color.border);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color.secondary);
    const auto& caps = base->snapshot.caps;
    // 小刻度在两个区段使用不同间距，缩短高 DPI 段仍保留足够的视觉参照。
    auto ticks = [&](double start, double end, int interval) {
        for (double value = start; value < end; value += interval) {
            const auto x = track->to_x(value);
            line(dc, x, y - scale(3), x, y + scale(4), color.border);
        }
    };
    ticks(track->low, track->pivot, 100);
    ticks(track->pivot, track->high, 1000);
    std::vector<std::uint16_t> labels;
    for (auto target : {track->low, 1000.0, 2000.0, 3000.0, track->pivot,
                        (track->pivot + track->high) / 2, track->high}) {
        if (target < track->low || target > track->high) continue;
        const auto value = snap_dpi(caps, target);
        if (std::find(labels.begin(), labels.end(), value) != labels.end()) continue;
        labels.push_back(value);
    }
    std::sort(labels.begin(), labels.end());
    int previous = track->left - scale(52);
    for (const auto value : labels) {
        const auto x = track->to_x(value);
        if (x - previous < scale(52) || (x != track->right && track->right - x < scale(52) && value != labels.front()))
            continue;
        previous = x;
        line(dc, x, y - scale(5), x, y + scale(6), color.secondary);
        RECT text{x - scale(36), y + scale(6), x + scale(36), rect.bottom};
        DrawTextW(dc, std::to_wstring(value).c_str(), -1, &text, DT_SINGLELINE | DT_CENTER | DT_NOPREFIX);
    }
    const auto markers = dpi_markers(*this, canvas, *track);
    const auto applied = applied_dpi_slot();
    const auto underline = (queued_preview && queued_preview->slot) || (preview_job && preview_job->slot) ?
        std::optional(marker) : applied;
    for (const auto& point : markers) {
        const auto center = (point.label.left + point.label.right) / 2;
        line(dc, center, point.label.bottom, point.x, y, color.border);
    }
    for (const auto& point : markers) {
        auto label = point.label;
        const auto tint = dpi_tint(point.slot);
        const auto text = std::to_wstring(point.slot + 1) + L" · " + std::to_wstring(draft->dpi.values[point.slot]);
        fill(dc, label, color.plot);
        SetTextColor(dc, tint);
        DrawTextW(dc, text.c_str(), -1, &label, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        if (underline == point.slot) {
            SIZE size{};
            GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
            const auto left = (label.left + label.right - size.cx) / 2;
            fill(dc, {left, label.bottom - scale(1), left + size.cx, label.bottom}, tint);
        }
    }
    for (bool selected_marker : {false, true}) {
        for (const auto& point : markers) {
            if ((marker == point.slot) != selected_marker) continue;
            const auto tint = dpi_tint(point.slot);
            SetDCPenColor(dc, selected_marker ? color.text : tint);
            SetDCBrushColor(dc, selected_marker || applied == point.slot ? tint : color.plot);
            const auto radius = scale(selected_marker ? 7 : 5);
            Ellipse(dc, point.x - radius, y - radius, point.x + radius + 1, y + radius + 1);
        }
    }
    SelectObject(dc, old_font);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}

/** 竖直电池的填充高度取实际百分比，充电时在图标内叠加闪电。 */
void Window::paint_battery(HWND canvas, HDC dc) const {
    RECT area{};
    GetClientRect(canvas, &area);
    fill(dc, area, color.bg);
    const RECT body{scale(1), scale(4), area.right - scale(1), area.bottom - scale(1)};
    const auto middle = (body.left + body.right) / 2;
    fill(dc, {middle - scale(4), scale(1), middle + scale(4), body.top}, color.secondary);
    SetDCBrushColor(dc, color.secondary);
    FrameRect(dc, &body, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if (!fresh || !selected) return;
    const auto& charge = devices.at(*selected).battery;
    if (!charge) return;
    auto level = body;
    InflateRect(&level, -scale(3), -scale(3));
    level.top = level.bottom - MulDiv(level.bottom - level.top, static_cast<int>(charge->percent), 100);
    fill(dc, level, charge->percent <= 15 && !charge->charging ? color.warning : color.ok);
    if (!charge->charging) return;
    const auto y = (body.top + body.bottom) / 2;
    const POINT bolt[]{{middle + scale(2), y - scale(8)}, {middle - scale(5), y + scale(1)},
                       {middle - scale(1), y + scale(1)}, {middle - scale(2), y + scale(8)},
                       {middle + scale(5), y - scale(2)}, {middle + scale(1), y - scale(2)}};
    const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, color.bg);
    SetDCBrushColor(dc, color.warning);
    Polygon(dc, bolt, static_cast<int>(std::size(bolt)));
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

/**
 * 实物图以 32 位预乘 BGRA 嵌入，GDI 混合时可保留真实边缘和主题背景。
 * 仅在按键页首次使用某个视图时加载，在进入托盘或退出时释放相应位图句柄。
 */
HBITMAP Window::mouse_photo() {
    const auto index = static_cast<std::size_t>(mouse_view);
    auto& photo = photos.at(index);
    if (!photo) photo = static_cast<HBITMAP>(LoadImageW(instance, MAKEINTRESOURCEW(201 + index),
                                                       IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
    return photo;
}

/** 使用和绘制相同的实物图坐标，窗口大小或 DPI 变化后热点仍贴在按键上。 */
void Window::hit_mouse(HWND canvas, POINT point) {
    if (busy || !known_diagram(*this)) return;
    RECT area{};
    BITMAP bitmap{};
    GetClientRect(canvas, &area);
    if (!GetObjectW(mouse_photo(), sizeof(bitmap), &bitmap)) return;
    const auto bounds = photo_bounds(area, mouse_view, bitmap);
    long best = scale(12) * scale(12);
    std::optional<unsigned> nearest;
    for (const auto& item : callouts(mouse_view)) {
        const auto anchor = photo_point(item.point, bounds);
        const auto dx = point.x - anchor.x, dy = point.y - anchor.y;
        const auto distance = dx * dx + dy * dy;
        if (distance < best) { best = distance; nearest = item.slot; }
    }
    if (nearest) select_mapping(*nearest);
}

/** 标签和图片热点共用绑定选择入口。受保护或只读按键仍显示绑定详情。 */
void Window::select_mapping(unsigned index) {
    slot = index;
    render();
    const auto action = control(action_id);
    if (IsWindowEnabled(action)) {
        SetFocus(action);
        SendMessageW(action, CB_SHOWDROPDOWN, TRUE, 0);
    }
}

/**
 * 先在画布上混合预乘透明的实物图，再用归一化图片坐标绘制引线和热点。
 * 标签是独立的原生按钮，画布根据实际图像尺寸计算热点，使缩放与切换视角后仍能点选。
 */
void Window::paint_mouse(HWND canvas, HDC dc) {
    RECT rect{};
    GetClientRect(canvas, &rect);
    fill(dc, rect, color.plot);
    const auto photo = mouse_photo();
    BITMAP bitmap{};
    if (!GetObjectW(photo, sizeof(bitmap), &bitmap)) {
        const auto old_font = SelectObject(dc, normal_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color.secondary);
        DrawTextW(dc, L"实物图无法加载", -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        SelectObject(dc, old_font);
        return;
    }
    const auto bounds = photo_bounds(rect, mouse_view, bitmap);
    auto source = CreateCompatibleDC(dc);
    if (!source) return;
    const auto old_photo = SelectObject(source, photo);
    AlphaBlend(dc, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
               source, 0, 0, bitmap.bmWidth, bitmap.bmHeight, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
    SelectObject(source, old_photo);
    DeleteDC(source);

    auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    for (const auto& item : callouts(mouse_view)) {
        const auto p = photo_point(item.point, bounds);
        const auto accent = slot == item.slot ? color.accent : color.secondary;
        const bool left = item.label.right < 200;
        const auto label = diagram_point({left ? item.label.right : item.label.left,
                                          (item.label.top + item.label.bottom) / 2}, rect);
        const auto elbow = (label.x + p.x) / 2;
        line(dc, label.x, label.y, elbow, label.y, accent);
        line(dc, elbow, label.y, p.x, p.y, accent);
        SetDCPenColor(dc, accent);
        SetDCBrushColor(dc, slot == item.slot ? color.accent : color.plot);
        const auto radius = scale(slot == item.slot ? 5 : 4);
        Ellipse(dc, p.x - radius, p.y - radius, p.x + radius + 1, p.y + radius + 1);
    }
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}
}
