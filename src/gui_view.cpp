#include "gui.hpp"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <shellapi.h>
#include <sstream>
#include <windowsx.h>

namespace lgh::gui {
namespace {
constexpr auto modifier_names = std::to_array<const wchar_t*>({
    L"左 Ctrl", L"左 Shift", L"左 Alt", L"左 Win", L"右 Ctrl", L"右 Shift", L"右 Alt", L"右 Win"
});
constexpr std::array dpi_colors{RGB(110, 185, 248), RGB(249, 154, 99), RGB(132, 224, 118),
                                RGB(249, 203, 80), RGB(198, 149, 248)};

// 布局令牌以 96 DPI 逻辑像素定义，主窗口和控件共用。
constexpr int gutter = 24, inset = 20, gap = 8, row = Window::control_height, quiet_row = 28;
constexpr int control_radius = 6, surface_radius = 12;
constexpr int header_divider = 72, nav_top = 148, panel_top = 188, content_top = panel_top + 74;
constexpr int status_top_gap = 8, status_action_gap = 6;
constexpr int settings_top = 92, startup_top = settings_top + 142;
constexpr int settings_notice_top = startup_top + row + gap, settings_notice_height = 22;
constexpr int evidence_status_height = 38, evidence_directory_height = 22;
constexpr int evidence_help_height = 38;
constexpr int dpi_card_gap = 12, dpi_card_padding = 6, dpi_label_height = 18, dpi_label_gap = 5;
constexpr int rate_tile_height = 64;
// 下拉框的顺序独立于注册表中用于兼容旧版本的数值。
constexpr std::array close_actions{CloseAction::ask, CloseAction::tray, CloseAction::exit, CloseAction::taskbar_and_tray};

/** 共用传输 PID 的地区型号按设备上报的完整型号词显示；缺少型号词时沿用设备表的组合名称。 */
std::string_view mouse_display_name(const Identity& identity) {
    const auto* model = mouse_model(identity);
    if (!model) return identity.name;
    if (model->wireless_pid == 0x4074 || model->usb_pid == 0xc092) {
        std::istringstream reported(identity.name);
        for (std::string word; reported >> word;) {
            if (model->usb_pid == 0xc092) {
                if (word == "G102") return "G102 LIGHTSYNC";
                if (word == "G203") return "G203 LIGHTSYNC";
            } else {
                if (word == "G304") return "G304 LIGHTSPEED";
                if (word == "G305") return "G305 LIGHTSPEED";
            }
        }
    }
    return model->name;
}

/** 测量状态文字的实际行高。短消息收起多余空间，错误或限制说明仍可折行。 */
int measure_status(const Window& app, int width) {
    constexpr int min_height = 18, max_height = 48;
    if (!app.message || !app.small_font) return min_height;
    const auto length = GetWindowTextLengthW(app.message);
    if (!length) return min_height;
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(app.message, text.data(), length + 1);
    const auto dc = GetDC(app.message);
    if (!dc) return min_height;
    const auto old = SelectObject(dc, app.small_font);
    RECT measure{0, 0, app.scale(width), 0};
    DrawTextW(dc, text.c_str(), -1, &measure, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(app.message, dc);
    const int logical = MulDiv(measure.bottom, 96, static_cast<int>(app.dpi)) + 2;
    return std::clamp(logical, min_height, max_height);
}

struct ViewLayout {
    int left, right, bottom, status_height, scroll_x, scroll_y, evidence_y, evidence_status_y;

    explicit ViewLayout(const Window& app) : scroll_x(app.scroll_x), scroll_y(app.scroll_y) {
        RECT client{};
        GetClientRect(app.hwnd, &client);
        const auto width = std::max(Window::min_client_width, MulDiv(client.right, 96, static_cast<int>(app.dpi)));
        const auto content_width = std::min(width - 2 * gutter, 1152);
        left = (width - content_width) / 2;
        right = left + content_width;
        status_height = measure_status(app, content_width);
        bottom = std::max(Window::min_client_height, MulDiv(client.bottom, 96, static_cast<int>(app.dpi)));
        const bool settings_warning = !app.startup_enabled || !app.settings_error.empty();
        evidence_y = (settings_warning ? settings_notice_top + settings_notice_height : startup_top + row) + 16;
        evidence_status_y = evidence_y + row + gap + evidence_help_height + (app.evidence_path.empty() ? 0 : evidence_directory_height);
    }

    int inner_left() const { return left + inset; }
    int updates_y() const { return evidence_status_y + evidence_status_height + gap; }
    int inner_width() const { return right - left - 2 * inset; }
    int actions_y() const { return bottom - row - 12; }
    int status_y() const { return actions_y() - status_action_gap - status_height; }
    int footer() const { return status_y() - status_top_gap; }
    int panel_bottom() const { return footer() - gap; }
    int rates_y() const { return content_top + 12; }
    int dpi_options_y() const { return panel_bottom() - inset - row; }
    int dpi_fields_y() const { return dpi_options_y() - row - (14 + std::min((bottom - Window::min_client_height) / 7, 56)); }
    int dpi_labels_y() const { return dpi_fields_y() - dpi_label_height - dpi_label_gap; }
    /** 返回整组的逻辑坐标，卡片四边留白及与下方控件的间距保持一致。 */
    RECT dpi_card(int index) const {
        const int total = inner_width() - 4 * dpi_card_gap;
        const int x = inner_left() + index * dpi_card_gap;
        return {x + total * index / 5, dpi_labels_y() - dpi_card_padding,
                x + total * (index + 1) / 5, dpi_fields_y() + row + dpi_card_padding};
    }
    RECT pixels(const Window& app, int x, int y, int w, int h) const {
        return {app.scale(x - scroll_x), app.scale(y - scroll_y),
                app.scale(x + w - scroll_x), app.scale(y + h - scroll_y)};
    }
};
constexpr unsigned max_callouts = 13;

constexpr auto diagram_labels = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"后退键", L"DPI Shift", L"前进键",
    L"滚轮左倾", L"滚轮右倾", L"顶部配置键", L"上方音量键", L"下方音量键"
});

struct Callout {
    unsigned slot;
    RECT label;
    POINT point;
};

// 标签使用 400 × 184 画布坐标，热点使用裁切后实物图/示意图中的千分比坐标。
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
constexpr std::array<Callout, 6> g304_callouts{{
    {0, {3, 18, 118, 44},   {310, 210}},
    {4, {3, 79, 118, 105},  {162, 400}},
    {3, {3, 140, 118, 166}, {156, 545}},
    {1, {282, 18, 397, 44}, {690, 210}},
    {2, {282, 79, 397, 105},{500, 215}},
    {5, {282, 140, 397, 166},{500, 342}}
}};

constexpr std::array<Callout, 8> legacy_top{{
    {0, {3, 4, 111, 30}, {336, 95}},
    {7, {3, 49, 111, 75}, {195, 168}},
    {6, {3, 94, 111, 120}, {172, 309}},
    {10, {3, 139, 111, 165}, {484, 245}},
    {1, {286, 4, 397, 30}, {766, 100}},
    {2, {286, 49, 397, 75}, {562, 164}},
    {9, {286, 94, 397, 120}, {641, 245}},
    {8, {286, 139, 397, 165}, {562, 477}}
}};

constexpr std::array<Callout, 3> legacy_side{{
    {5, {3, 42, 111, 68}, {282, 282}},
    {4, {286, 52, 397, 78}, {576, 373}},
    {3, {286, 113, 397, 139}, {671, 532}}
}};

constexpr std::array<Callout, 3> simple_top{{
    {0, {3, 22, 111, 48}, {273, 141}},
    {1, {286, 22, 397, 48}, {719, 141}},
    {2, {3, 95, 111, 121}, {500, 191}}
}};

constexpr std::array<Callout, 4> dpi_top{{
    {0, {3, 19, 111, 45}, {273, 141}},
    {1, {286, 19, 397, 45}, {719, 141}},
    {2, {3, 95, 111, 121}, {500, 191}},
    {5, {286, 95, 397, 121}, {500, 377}}
}};

constexpr std::array<Callout, 2> g102_side{{
    {4, {3, 51, 111, 77}, {545, 341}},
    {3, {286, 95, 397, 121}, {610, 495}}
}};

constexpr std::array<Callout, 2> g703_side{{
    {4, {3, 51, 111, 77}, {505, 341}},
    {3, {286, 95, 397, 121}, {560, 495}}
}};

constexpr std::array<Callout, 2> gpx_side{{
    {4, {3, 51, 111, 77}, {525, 341}},
    {3, {286, 95, 397, 121}, {588, 495}}
}};

constexpr std::array<Callout, 2> gpw_side{{
    {4, {3, 51, 111, 77}, {429, 341}},
    {3, {3, 108, 111, 134}, {480, 495}}
}};

constexpr std::array<Callout, 6> gpw_top{{
    {0, {3, 9, 111, 35}, {273, 118}},
    {2, {3, 64, 111, 90}, {500, 191}},
    {5, {286, 149, 397, 175}, {875, 877}},
    {1, {286, 9, 397, 35}, {719, 118}},
    {7, {286, 55, 397, 81}, {914, 382}},
    {6, {286, 102, 397, 128}, {914, 500}}
}};

constexpr std::array<Callout, 7> g903_top{{
    {0, {3, 7, 111, 33}, {266, 114}},
    {9, {3, 64, 111, 90}, {422, 250}},
    {7, {3, 122, 111, 148}, {500, 432}},
    {1, {286, 5, 397, 31}, {742, 114}},
    {2, {286, 52, 397, 78}, {500, 164}},
    {10, {286, 99, 397, 125}, {578, 250}},
    {8, {286, 146, 397, 172}, {500, 500}}
}};

constexpr std::array<Callout, 4> g903_side{{
    {4, {3, 49, 111, 75}, {460, 341}},
    {3, {3, 108, 111, 134}, {510, 495}},
    {6, {286, 49, 397, 75}, {870, 341}},
    {5, {286, 108, 397, 134}, {870, 495}}
}};

constexpr std::array<Callout, 7> g604_top{{
    {0, {3, 5, 111, 31}, {352, 100}},
    {10, {3, 51, 111, 77}, {195, 168}},
    {9, {3, 97, 111, 123}, {172, 309}},
    {11, {3, 143, 111, 169}, {484, 245}},
    {1, {286, 9, 397, 35}, {750, 100}},
    {2, {286, 65, 397, 91}, {562, 164}},
    {12, {286, 121, 397, 147}, {641, 245}}
}};

constexpr std::array<Callout, 6> g604_side{{
    {3, {3, 31, 111, 57}, {322, 295}},
    {4, {3, 82, 111, 108}, {322, 427}},
    {5, {3, 133, 111, 159}, {322, 559}},
    {6, {286, 31, 397, 57}, {567, 295}},
    {7, {286, 82, 397, 108}, {567, 427}},
    {8, {286, 133, 397, 159}, {567, 559}}
}};


std::span<const Callout> callouts(DiagramKind kind, MouseView view) {
    const bool top = view == MouseView::top;
    switch (kind) {
    case DiagramKind::g502x: return top ? std::span<const Callout>(top_callouts) : side_callouts;
    case DiagramKind::legacy: return top ? std::span<const Callout>(legacy_top) : legacy_side;
    case DiagramKind::g102: return top ? std::span<const Callout>(dpi_top) : g102_side;
    case DiagramKind::g703: return top ? std::span<const Callout>(dpi_top) : g703_side;
    case DiagramKind::gpx: return top ? std::span<const Callout>(simple_top) : gpx_side;
    case DiagramKind::gpw: return top ? std::span<const Callout>(gpw_top) : gpw_side;
    case DiagramKind::g903: return top ? std::span<const Callout>(g903_top) : g903_side;
    case DiagramKind::g604: return top ? std::span<const Callout>(g604_top) : g604_side;

    case DiagramKind::g304: return g304_callouts;
    default: return {};
    }
}

bool callout_visible(DiagramKind kind, MouseView view, unsigned slot) {
    const auto list = callouts(kind, view);
    return std::any_of(list.begin(), list.end(), [slot](const Callout& item) { return item.slot == slot; });
}

MouseView view_for_slot(DiagramKind kind, unsigned slot) {
    return callout_visible(kind, MouseView::side, slot) ? MouseView::side : MouseView::top;
}

/** 只在槽位数量与模具一致时展示图和名称，保留非标准固件的通用槽位列表。 */
const PhysicalLayout* editor_layout(const Window& app) {
    if (!app.base || !app.draft) return nullptr;
    const auto& id = app.base->snapshot.identity;
    const auto* entry = physical_layout(mouse_model(id));
    // SUPERLIGHT 2 仅共用五键外形，写入能力仍由独立的格式与采证检查决定。
    if (!entry && link_support(id) && identity_has_pid(id, 0xc09b) && identity_has_pid(id, 0x40a9))
        entry = physical_layout(mouse_model(0xc094));
    const auto count = app.draft->original.buttons.size();
    return entry && (count == entry->names.size() || count == entry->min_buttons) ? entry : nullptr;
}

std::span<const wchar_t* const> physical_buttons(const Window& app) {
    const auto* entry = editor_layout(app);
    return entry ? entry->names.first(app.draft->original.buttons.size()) : std::span<const wchar_t* const>{};
}

const wchar_t* callout_label(const Window& app, DiagramKind kind, unsigned slot) {
    if (kind == DiagramKind::g502x) {
        if ((slot == 9 || slot == 10) && mouse_model(app.base->snapshot.identity)->usb_pid != 0xc098)
            return slot == 9 ? L"左键旁上键" : L"左键旁下键";
        return diagram_labels.at(slot);
    }
    if (kind == DiagramKind::g604 && slot >= 3 && slot <= 10) {
        constexpr std::array names{L"G4 下排前", L"G5 下排中", L"G6 下排后", L"G7 上排前",
                                   L"G8 上排中", L"G9 上排后", L"DPI−", L"DPI+"};
        return names.at(slot - 3);
    }
    if (kind == DiagramKind::legacy && slot >= 3 && slot <= 8) {
        constexpr std::array names{L"G4 后退", L"G5 前进", L"DPI Shift", L"G7 下键", L"G8 上键", L"G9 配置"};
        return names.at(slot - 3);
    }
    if (kind == DiagramKind::g903 && (slot == 5 || slot == 6)) return slot == 5 ? L"G6 右后键" : L"G7 右前键";
    return physical_buttons(app)[slot];
}

POINT diagram_point(POINT point, RECT area) {
    return {MulDiv(point.x, area.right, 400), MulDiv(point.y, area.bottom, 184)};
}

/** 保持原图比例，在各视角预留的空间内居中，以便坐标始终和鼠标一致。 */
RECT fit_bounds(RECT area, RECT limits, int aspect_w, int aspect_h) {
    const auto a = diagram_point({limits.left, limits.top}, area);
    const auto b = diagram_point({limits.right, limits.bottom}, area);
    int width = b.x - a.x, height = b.y - a.y;
    if (MulDiv(width, aspect_h, aspect_w) <= height) height = MulDiv(width, aspect_h, aspect_w);
    else width = MulDiv(height, aspect_w, aspect_h);
    const auto x = (a.x + b.x - width) / 2, y = (a.y + b.y - height) / 2;
    return {x, y, x + width, y + height};
}

POINT photo_point(POINT point, RECT bounds) {
    return {bounds.left + MulDiv(point.x, bounds.right - bounds.left, 1000),
            bounds.top + MulDiv(point.y, bounds.bottom - bounds.top, 1000)};
}

DiagramKind diagram_kind(const Window& app) {
    const auto* entry = editor_layout(app);
    return entry ? entry->kind : DiagramKind::none;
}

bool has_diagram_views(DiagramKind kind) { return kind != DiagramKind::none && kind != DiagramKind::g304; }

/** G502 X 侧视图沿用原有右偏构图，新插图居中以容纳两侧标签。 */
RECT photo_bounds(RECT area, DiagramKind kind, MouseView view, const BITMAP& bitmap) {
    const RECT limits = kind == DiagramKind::g502x && view == MouseView::side
        ? RECT{145, 1, 351, 181} : RECT{113, 1, 285, 181};
    return fit_bounds(area, limits, bitmap.bmWidth, bitmap.bmHeight);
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

struct DpiMarker { unsigned slot; int x; RECT label; };

/** 节点保留真实横坐标，档位框按 DPI 从低到高逐级升高。相邻框横向避让，仍可独立点击。 */
std::vector<DpiMarker> dpi_markers(const Window& app, HWND hwnd, const DpiAxis& track) {
    std::vector<DpiMarker> markers;
    for (unsigned i = 0; i < app.draft->dpi.values.size(); ++i)
        if (const auto value = app.draft->dpi.values[i]) markers.push_back({i, track.to_x(value), {}});
    if (markers.empty()) return markers;
    const auto& values = app.draft->dpi.values;
    std::stable_sort(markers.begin(), markers.end(), [&](const auto& a, const auto& b) { return values[a.slot] < values[b.slot]; });
    RECT bounds{};
    GetClientRect(hwnd, &bounds);
    const auto width = app.scale(80), height = app.scale(22);
    const auto baseline = app.dpi_axis_y;
    const auto near_top = baseline - app.scale(17) - height;
    const auto rise = std::max(0, near_top - app.scale(10));
    LONG next_left = app.scale(4);
    const int count = static_cast<int>(markers.size()), pitch = width + app.scale(4);
    if (near_top < 0 || bounds.right < next_left + count * pitch) return {};
    for (int i = 0; i < count; ++i) {
        auto& marker = markers[static_cast<std::size_t>(i)];
        // 为右侧剩余框预留宽度，多个档位重合在端点时也不会超出画布。
        const auto limit = bounds.right - app.scale(4) - width - (count - i - 1) * pitch;
        const LONG left = std::clamp<LONG>(marker.x - width / 2, next_left, limit);
        const auto top = near_top - (count == 1 ? 0 : MulDiv(i, rise, count - 1));
        marker.label = {left, top, left + width, top + height};
        next_left = left + pitch;
    }
    return markers;
}

/** 标签和圆点共用命中区域；圆点重合时优先响应位于最上层的编辑档位。 */
std::optional<DpiMarker> marker_at(const Window& app, HWND canvas, POINT point) {
    const auto track = axis(app, canvas);
    if (!track) return {};
    const auto markers = dpi_markers(app, canvas, *track);
    auto best = app.scale(13);
    std::optional<DpiMarker> hit;
    const auto near_axis = std::abs(point.y - app.dpi_axis_y) <= app.scale(10);
    for (const auto& candidate : markers) {
        if (PtInRect(&candidate.label, point)) return candidate;
        const auto distance = std::abs(static_cast<int>(point.x) - candidate.x);
        if (near_axis && (distance < best || (distance == best && candidate.slot == app.marker))) {
            hit = candidate;
            best = distance;
        }
    }
    return hit;
}

struct DibSurface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    std::uint32_t* bits = nullptr;
    DibSurface(HDC ref_dc, int width, int height) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(ref_dc);
        void* raw = nullptr;
        bitmap = dc ? CreateDIBSection(ref_dc, &info, DIB_RGB_COLORS, &raw, nullptr, 0) : nullptr;
        if (dc && bitmap && raw) {
            bits = static_cast<std::uint32_t*>(raw);
            previous = SelectObject(dc, bitmap);
        }
    }
    DibSurface(const DibSurface&) = delete;
    DibSurface& operator=(const DibSurface&) = delete;
    ~DibSurface() {
        if (dc && previous) SelectObject(dc, previous);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
};

/**
 * 按当前按钮前景色和 DPI 尺寸以 4 倍超采样栅格化 GitHub 标志轮廓，
 * 避免小尺寸图标的斜边和曲线出现锯齿，同时保留原生按钮文字供辅助技术和提示框使用。
 */
void paint_github_icon(HDC dc, RECT rect, COLORREF foreground, int target_size) {
    const int icon_size = std::min({target_size, static_cast<int>(rect.right - rect.left),
                                    static_cast<int>(rect.bottom - rect.top)});
    if (icon_size <= 0) return;
    constexpr int oversample = 4;
    const int super_size = icon_size * oversample;
    DibSurface super(dc, super_size, super_size), out(dc, icon_size, icon_size);
    if (!super.bits || !out.bits) return;
    std::fill_n(super.bits, static_cast<std::size_t>(super_size) * static_cast<std::size_t>(super_size), 0u);
    auto pt = [&](double x, double y) -> POINT {
        return {static_cast<LONG>(std::lround(x * super_size / 24.0)),
                static_cast<LONG>(std::lround(y * super_size / 24.0))};
    };
    // 24×24 标准 GitHub Invertocat 轮廓（25 段三次贝塞尔闭合路径）。
    const std::array<POINT, 75> curves{{
        pt(5.923, 1.0),    pt(1.0, 5.923),    pt(1.0, 12.0),
        pt(1.0, 16.867),   pt(4.149, 20.979), pt(8.521, 22.436),
        pt(9.071, 22.537), pt(9.271, 22.198), pt(9.271, 21.906),
        pt(9.271, 21.644), pt(9.256, 20.775), pt(9.256, 19.854),
        pt(6.494, 20.363), pt(5.777, 19.180), pt(5.557, 18.562),
        pt(5.433, 18.245), pt(4.897, 17.269), pt(4.430, 17.008),
        pt(4.045, 16.801), pt(3.494, 16.293), pt(4.416, 16.279),
        pt(5.282, 16.265), pt(5.901, 17.076), pt(6.107, 17.407),
        pt(7.097, 19.070), pt(8.678, 18.603), pt(9.311, 18.314),
        pt(9.407, 17.599), pt(9.696, 17.118), pt(10.012, 16.843),
        pt(7.564, 16.568), pt(5.007, 15.619), pt(5.007, 11.411),
        pt(5.007, 10.215), pt(5.433, 9.225),  pt(6.135, 8.455),
        pt(6.024, 8.180),  pt(5.639, 7.053),  pt(6.245, 5.540),
        pt(6.245, 5.540),  pt(7.166, 5.252),  pt(9.269, 6.668),
        pt(10.149, 6.421), pt(11.084, 6.297), pt(12.019, 6.297),
        pt(12.955, 6.297), pt(13.890, 6.421), pt(14.769, 6.668),
        pt(16.873, 5.238), pt(17.794, 5.540), pt(17.794, 5.540),
        pt(18.399, 7.053), pt(18.015, 8.180), pt(17.905, 8.455),
        pt(18.606, 9.225), pt(19.032, 10.202),pt(19.032, 11.411),
        pt(19.032, 15.633),pt(16.461, 16.568),pt(14.013, 16.843),
        pt(14.412, 17.187),pt(14.756, 17.847),pt(14.756, 18.878),
        pt(14.756, 20.349),pt(14.742, 21.532),pt(14.742, 21.903),
        pt(14.742, 22.192),pt(14.948, 22.545),pt(15.498, 22.436),
        pt(19.851, 20.979),pt(23.0, 16.867),  pt(23.0, 12.0),
        pt(23.0, 5.923),   pt(18.077, 1.0),   pt(12.0, 1.0),
    }};
    const auto old_pen = SelectObject(super.dc, GetStockObject(NULL_PEN));
    const auto old_brush = SelectObject(super.dc, GetStockObject(DC_BRUSH));
    SetPolyFillMode(super.dc, WINDING);
    SetDCBrushColor(super.dc, RGB(255, 255, 255));
    const auto start = pt(12.0, 1.0);
    BeginPath(super.dc);
    MoveToEx(super.dc, start.x, start.y, nullptr);
    PolyBezierTo(super.dc, curves.data(), static_cast<DWORD>(curves.size()));
    CloseFigure(super.dc);
    EndPath(super.dc);
    FillPath(super.dc);
    SelectObject(super.dc, old_brush);
    SelectObject(super.dc, old_pen);
    GdiFlush();

    const unsigned fg_r = GetRValue(foreground), fg_g = GetGValue(foreground), fg_b = GetBValue(foreground);
    for (int y = 0; y < icon_size; ++y) {
        for (int x = 0; x < icon_size; ++x) {
            unsigned sum = 0;
            for (int sy = 0; sy < oversample; ++sy) {
                const auto* row_bits = super.bits +
                    static_cast<std::size_t>(y * oversample + sy) * static_cast<std::size_t>(super_size) +
                    static_cast<std::size_t>(x * oversample);
                for (int sx = 0; sx < oversample; ++sx) sum += row_bits[sx] & 0xffu;
            }
            const auto alpha = static_cast<std::uint32_t>((sum + 8u) / 16u);
            const auto r = static_cast<std::uint32_t>((fg_r * alpha + 127u) / 255u);
            const auto g = static_cast<std::uint32_t>((fg_g * alpha + 127u) / 255u);
            const auto b = static_cast<std::uint32_t>((fg_b * alpha + 127u) / 255u);
            out.bits[static_cast<std::size_t>(y) * static_cast<std::size_t>(icon_size) +
                     static_cast<std::size_t>(x)] = (alpha << 24) | (r << 16) | (g << 8) | b;
        }
    }
    const int left = (rect.left + rect.right - icon_size) / 2;
    const int top = (rect.top + rect.bottom - icon_size) / 2;
    AlphaBlend(dc, left, top, icon_size, icon_size, out.dc, 0, 0, icon_size, icon_size,
               {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
}

/** 以 4 倍超采样绘制 G304 / G305 俯视矢量示意图，随主题和高对比度配色自动适配。 */
void paint_g304_schematic(HDC dc, RECT bounds, const Window::Palette& color, unsigned selected_slot, int pen_px) {
    const int width = static_cast<int>(bounds.right - bounds.left);
    const int height = static_cast<int>(bounds.bottom - bounds.top);
    if (width <= 0 || height <= 0) return;
    constexpr int oversample = 4;
    const int super_w = width * oversample, super_h = height * oversample;
    DibSurface super(dc, super_w, super_h), out(dc, width, height);
    if (!super.bits || !out.bits) return;
    fill(super.dc, {0, 0, super_w, super_h}, color.plot);

    auto pt = [&](double x, double y) -> POINT {
        return {static_cast<LONG>(std::lround(x * super_w / 1000.0)),
                static_cast<LONG>(std::lround(y * super_h / 1000.0))};
    };
    const int stroke = std::max(4, pen_px * oversample);
    const int seam_stroke = std::max(3, stroke * 3 / 4);
    auto capsule = [&](double x1, double y1, double x2, double y2, double radius,
                       COLORREF face, COLORREF edge, int edge_width) {
        const auto a = pt(x1, y1), b = pt(x2, y2);
        const int r = static_cast<int>(std::lround(radius * super_w / 1000.0));
        const auto pen = CreatePen(PS_SOLID, edge_width, edge);
        const auto old_pen = SelectObject(super.dc, pen ? pen : GetStockObject(DC_PEN));
        const auto old_brush = SelectObject(super.dc, GetStockObject(DC_BRUSH));
        if (!pen) SetDCPenColor(super.dc, edge);
        SetDCBrushColor(super.dc, face);
        RoundRect(super.dc, a.x, a.y, b.x, b.y, 2 * r, 2 * r);
        SelectObject(super.dc, old_brush);
        SelectObject(super.dc, old_pen);
        if (pen) DeleteObject(pen);
    };

    // 侧键先画在左腰边沿下方，由机身轮廓顺滑遮住内侧边缘。
    capsule(134, 336, 224, 462, 24, selected_slot == 4 ? color.accent_bg : color.field,
            selected_slot == 4 ? color.accent : color.border, stroke);
    capsule(128, 478, 218, 608, 24, selected_slot == 3 ? color.accent_bg : color.field,
            selected_slot == 3 ? color.accent : color.border, stroke);

    const std::array<POINT, 18> contour{{
        pt(645, 38), pt(756, 78), pt(778, 170),
        pt(796, 260), pt(834, 410), pt(828, 560),
        pt(820, 770), pt(700, 962), pt(500, 962),
        pt(300, 962), pt(180, 770), pt(172, 560),
        pt(166, 410), pt(204, 260), pt(222, 170),
        pt(244, 78), pt(355, 38), pt(500, 38)
    }};
    {
        const auto body_pen = CreatePen(PS_SOLID, stroke, color.border);
        const auto old_pen = SelectObject(super.dc, body_pen ? body_pen : GetStockObject(DC_PEN));
        const auto old_brush = SelectObject(super.dc, GetStockObject(DC_BRUSH));
        if (!body_pen) SetDCPenColor(super.dc, color.border);
        SetDCBrushColor(super.dc, color.raised);
        const auto start = contour.back();
        BeginPath(super.dc);
        MoveToEx(super.dc, start.x, start.y, nullptr);
        PolyBezierTo(super.dc, contour.data(), static_cast<DWORD>(contour.size()));
        CloseFigure(super.dc);
        EndPath(super.dc);
        StrokeAndFillPath(super.dc);
        SelectObject(super.dc, old_brush);
        SelectObject(super.dc, old_pen);
        if (body_pen) DeleteObject(body_pen);
    }

    {
        const auto seam_pen = CreatePen(PS_SOLID, seam_stroke, color.divider);
        const auto old_pen = SelectObject(super.dc, seam_pen ? seam_pen : GetStockObject(DC_PEN));
        if (!seam_pen) SetDCPenColor(super.dc, color.divider);
        const auto seam_start = pt(202, 386);
        const std::array<POINT, 3> seam{{pt(350, 422), pt(650, 422), pt(798, 386)}};
        MoveToEx(super.dc, seam_start.x, seam_start.y, nullptr);
        PolyBezierTo(super.dc, seam.data(), static_cast<DWORD>(seam.size()));
        const auto split = [&](double y1, double y2) {
            const auto p1 = pt(500, y1), p2 = pt(500, y2);
            MoveToEx(super.dc, p1.x, p1.y, nullptr);
            LineTo(super.dc, p2.x, p2.y);
        };
        split(42, 128);
        split(300, 312);
        split(374, 412);
        SelectObject(super.dc, old_pen);
        if (seam_pen) DeleteObject(seam_pen);
    }

    capsule(444, 134, 556, 294, 44, selected_slot == 2 ? color.accent_bg : color.field,
            selected_slot == 2 ? color.accent : color.border, stroke);
    {
        const auto tread_pen = CreatePen(PS_SOLID, std::max(2, seam_stroke),
                                         selected_slot == 2 ? color.accent : color.divider);
        const auto old_pen = SelectObject(super.dc, tread_pen ? tread_pen : GetStockObject(DC_PEN));
        if (!tread_pen) SetDCPenColor(super.dc, color.divider);
        for (const double y : {180.0, 214.0, 248.0}) {
            const auto l = pt(468, y), r = pt(532, y);
            MoveToEx(super.dc, l.x, l.y, nullptr);
            LineTo(super.dc, r.x, r.y);
        }
        SelectObject(super.dc, old_pen);
        if (tread_pen) DeleteObject(tread_pen);
    }
    capsule(464, 316, 536, 370, 22, selected_slot == 5 ? color.accent_bg : color.field,
            selected_slot == 5 ? color.accent : color.border, stroke);
    GdiFlush();

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            unsigned sum_r = 0, sum_g = 0, sum_b = 0;
            for (int sy = 0; sy < oversample; ++sy) {
                const auto* row_bits = super.bits +
                    static_cast<std::size_t>(y * oversample + sy) * static_cast<std::size_t>(super_w) +
                    static_cast<std::size_t>(x * oversample);
                for (int sx = 0; sx < oversample; ++sx) {
                    const auto px = row_bits[sx];
                    sum_r += (px >> 16) & 0xffu;
                    sum_g += (px >> 8) & 0xffu;
                    sum_b += px & 0xffu;
                }
            }
            const auto r = static_cast<std::uint32_t>((sum_r + 8u) / 16u);
            const auto g = static_cast<std::uint32_t>((sum_g + 8u) / 16u);
            const auto b = static_cast<std::uint32_t>((sum_b + 8u) / 16u);
            out.bits[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] =
                (r << 16) | (g << 8) | b;
        }
    }
    BitBlt(dc, bounds.left, bounds.top, width, height, out.dc, 0, 0, SRCCOPY);
}

/** 仅在指针进入或离开时刷新状态。按钮按下、原生焦点及组合框交互仍由 Win32 管理。 */
void track_hover(Window& app, HWND hwnd, UINT message) {
    if (message == WM_MOUSEMOVE && app.hovered != hwnd && IsWindowEnabled(hwnd)) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        if (!TrackMouseEvent(&track)) return;
        if (app.hovered) InvalidateRect(app.hovered, nullptr, FALSE);
        app.hovered = hwnd;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if ((message == WM_MOUSELEAVE || message == WM_NCDESTROY) && app.hovered == hwnd) {
        app.hovered = nullptr;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

LRESULT CALLBACK button_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    if (message == WM_ERASEBKGND) return 1;
    track_hover(*reinterpret_cast<Window*>(context), hwnd, message);
    return DefSubclassProc(hwnd, message, w, l);
}

/** 用滑块位置区分档位开关的两种状态，高对比度下使用系统选中和禁用色。 */
void paint_dpi_switch(const Window& app, HDC dc, RECT area, COLORREF card_surface,
                      bool checked, bool enabled, bool hot, bool pressed) {
    const auto& color = app.color;
    const int width = app.scale(32), height = app.scale(18);
    const int x = (area.right - width) / 2, y = (area.bottom - height) / 2;
    const RECT rail{x, y, x + width, y + height};
    const auto checked_face = color.high_contrast ? color.accent :
        mix(color.accent_bg, color.accent, pressed ? 28 : hot ? 18 : 8);
    const auto face = !enabled ? card_surface : checked ? checked_face :
        pressed ? color.pressed : hot ? color.hover : color.field;
    const auto edge = !enabled ? color.disabled : checked && !color.high_contrast && !hot
        ? mix(color.accent_bg, color.accent, 64) : checked ? color.accent : hot ? color.text : color.border;
    rounded(dc, rail, height / 2, face, edge);
    const int pad = app.scale(3), knob = height - 2 * pad;
    const int knob_x = checked ? rail.right - pad - knob : rail.left + pad;
    const auto ink = !enabled ? color.disabled : !checked ? color.secondary :
        color.high_contrast ? color.on_accent : color.accent;
    rounded(dc, {knob_x, y + pad, knob_x + knob, y + pad + knob}, knob / 2, ink, ink);
}

/** 自绘外观沿用原生 Button 的选中状态、焦点与按键处理。 */
LRESULT CALLBACK checkbox_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR owner, DWORD_PTR context) {
    auto& app = *reinterpret_cast<Window*>(owner);
    const auto& palette = *reinterpret_cast<const Window::Palette*>(context);
    track_hover(app, hwnd, message);
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        RECT area{};
        GetClientRect(hwnd, &area);
        const int id = GetDlgCtrlID(hwnd);
        const bool dpi_switch = id >= dpi_enable_first && id < dpi_enable_first + 5;
        const auto switch_surface = dpi_switch
            ? app.dpi_card_surface(static_cast<unsigned>(id - dpi_enable_first))
            : palette.panel;
        fill(dc, area, switch_surface);
        const bool checked = SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const bool enabled = IsWindowEnabled(hwnd) != FALSE;
        const bool hot = enabled && app.hovered == hwnd;
        const bool focused = GetFocus() == hwnd && !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        if (dpi_switch) {
            const bool pressed = enabled && (SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED);
            paint_dpi_switch(app, dc, area, switch_surface, checked, enabled, hot, pressed);
            if (focused) {
                InflateRect(&area, -app.scale(2), -app.scale(3));
                DrawFocusRect(dc, &area);
            }
            EndPaint(hwnd, &paint);
            return 0;
        }
        const int size = app.scale(16);
        const auto top = (area.bottom - size) / 2;
        const RECT box{0, top, size, top + size};
        rounded(dc, box, app.scale(3), checked ? palette.accent : hot ? palette.hover : palette.field,
                !enabled ? palette.divider : checked || hot ? palette.accent : palette.border);
        if (checked) {
            const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
            line(dc, app.scale(3), top + app.scale(8), app.scale(7), top + app.scale(12), palette.on_accent);
            line(dc, app.scale(7), top + app.scale(12), app.scale(13), top + app.scale(4), palette.on_accent);
            SelectObject(dc, pen);
        }
        wchar_t label[64]{};
        const auto length = GetWindowTextW(hwnd, label, static_cast<int>(std::size(label)));
        const auto font = SelectObject(dc, app.normal_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, enabled ? palette.text : palette.disabled);
        area.left = size + app.scale(8);
        DrawTextW(dc, label, length, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        if (focused) {
            SIZE text{};
            GetTextExtentPoint32W(dc, label, length, &text);
            area.right = std::min(area.right, area.left + text.cx + app.scale(3));
            DrawFocusRect(dc, &area);
        }
        SelectObject(dc, font);
        EndPaint(hwnd, &paint);
        return 0;
    }
    const auto result = DefSubclassProc(hwnd, message, w, l);
    if (message == BM_SETCHECK || message == BM_SETSTATE || message == WM_ENABLE || message == WM_SETFOCUS ||
        message == WM_KILLFOCUS || message == WM_UPDATEUISTATE)
        InvalidateRect(hwnd, nullptr, FALSE);
    return result;
}

/** 只替换组合框收起时的绘制，仍使用系统的列表、键盘导航和辅助功能。 */
LRESULT CALLBACK combo_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    auto& app = *reinterpret_cast<Window*>(context);
    track_hover(app, hwnd, message);
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        const auto id = static_cast<UINT>(GetDlgCtrlID(hwnd));
        const bool in_panel = id != device_id && id != profile_id;
        const bool enabled = IsWindowEnabled(hwnd) != FALSE;
        const int selected = selection(hwnd);
        const bool read_only = !enabled && selected >= 0;
        const auto& color = app.color;
        const auto surface = in_panel ? (app.shows_dpi_page() ? color.dpi_panel : color.panel) : color.bg;
        const auto face = read_only ? color.read_only : !enabled ? surface : app.hovered == hwnd ? color.hover : color.field;
        fill(dc, rect, surface);
        relief(dc, rect, app.scale(control_radius), face, enabled ? color.border : color.divider, color, true);
        DRAWITEMSTRUCT item{};
        item.CtlType = ODT_COMBOBOX;
        item.CtlID = id;
        item.itemID = static_cast<UINT>(selected);
        item.itemState = ODS_COMBOBOXEDIT;
        item.hwndItem = hwnd;
        item.hDC = dc;
        item.rcItem = rect;
        if (enabled || id == device_id) item.rcItem.right -= app.scale(24);
        app.draw_item(item, color);
        if (enabled || id == device_id) {
            const auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
            const int x = rect.right - app.scale(14), y = rect.bottom / 2;
            const auto chevron = enabled ? color.secondary : color.disabled;
            line(dc, x - app.scale(4), y - app.scale(2), x, y + app.scale(2), chevron);
            line(dc, x, y + app.scale(2), x + app.scale(5), y - app.scale(3), chevron);
            SelectObject(dc, old_pen);
        }
        if (app.show_combo_focus && GetFocus() == hwnd &&
            !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
            auto cue = item.rcItem;
            InflateRect(&cue, -app.scale(5), -app.scale(4));
            DrawFocusRect(dc, &cue);
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    const auto result = DefSubclassProc(hwnd, message, w, l);
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE ||
        message == WM_UPDATEUISTATE || message == CB_SHOWDROPDOWN)
        InvalidateRect(hwnd, nullptr, FALSE);
    return result;
}

void caret_to_end(HWND edit) {
    const auto end = GetWindowTextLengthW(edit);
    SendMessageW(edit, EM_SETSEL, static_cast<WPARAM>(end), end);
}

/** 首次点入档位从末尾编辑，再次点击同一输入框仍可在数字中定位光标。 */
LRESULT CALLBACK dpi_edit_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    const bool entering = message == WM_LBUTTONDOWN && GetFocus() != hwnd;
    const auto result = DefSubclassProc(hwnd, message, w, l);
    if (message == WM_LBUTTONDOWN) {
        auto& app = *reinterpret_cast<Window*>(context);
        const auto index = static_cast<unsigned>(GetDlgCtrlID(hwnd) - dpi_value_first);
        if (app.can_edit_dpi() && app.dpi_valid[index]) app.select_dpi(index, app.draft->dpi.values[index], false);
        if (entering) caret_to_end(hwnd);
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
            const auto index = static_cast<unsigned>(kind - 3);
            const auto edit = app.control(dpi_value_first + static_cast<int>(index));
            const bool focused = GetFocus() == edit;
            const bool read_only = !IsWindowEnabled(edit) || (GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY);
            // 输入槽统一使用主题底色，档位色只出现在文字和边框上。
            const auto face = read_only ? app.color.read_only : app.color.field;
            auto edge = read_only ? app.color.divider : app.color.border;
            if (!app.color.high_contrast && app.draft && app.draft->dpi.values[index]) {
                const auto tint = app.dpi_tint(index);
                edge = mix(face, tint, app.marker == index ? 69 : 52);
            }
            const auto border = !app.dpi_valid[index] ? app.color.warning :
                focused ? app.color.accent : edge;
            fill(dc, rect, app.dpi_card_surface(index));
            relief(dc, rect, app.scale(control_radius), face, border, app.color, true);
            if (focused) {
                fill(dc, {rect.left + app.scale(control_radius), rect.bottom - app.scale(3),
                          rect.right - app.scale(control_radius), rect.bottom - 1}, border);
            }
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
        if (IsWindowEnabled(edit)) { SetFocus(edit); caret_to_end(edit); }
        return 0;
    }
    if (kind == 1 && app.draft) {
        if (message == WM_SETCURSOR && app.can_edit_dpi()) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd, &point);
            if (app.dragging >= 0 || marker_at(app, hwnd, point)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        if (message == WM_LBUTTONDOWN && app.can_edit_dpi()) {
            const POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (const auto hit = marker_at(app, hwnd, point)) {
                app.dragging = static_cast<int>(hit->slot);
                app.drag_offset = static_cast<int>(point.x) - hit->x;
                app.drag_origin = static_cast<int>(point.x);
                SetCapture(hwnd);
                app.select_dpi(hit->slot, app.draft->dpi.values[hit->slot]);
                const auto edit = app.control(dpi_value_first + app.dragging);
                SetFocus(edit);
                caret_to_end(edit);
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
            if (message == WM_LBUTTONUP) {
                caret_to_end(app.control(dpi_value_first + app.dragging));
                ReleaseCapture();
            }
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
    color = apply_window_theme(hwnd);
    if (bg_brush) DeleteObject(bg_brush);
    if (panel_brush) DeleteObject(panel_brush);
    if (dpi_panel_brush) DeleteObject(dpi_panel_brush);
    if (field_brush) DeleteObject(field_brush);
    bg_brush = CreateSolidBrush(color.bg);
    panel_brush = CreateSolidBrush(color.panel);
    dpi_panel_brush = CreateSolidBrush(color.dpi_panel);
    field_brush = CreateSolidBrush(color.field);
}

void Window::style_checkbox(HWND checkbox, const Palette& palette) {
    SetWindowSubclass(checkbox, checkbox_proc, reinterpret_cast<UINT_PTR>(this),
                      reinterpret_cast<DWORD_PTR>(&palette));
}

void Window::style_button(HWND button) {
    SetWindowSubclass(button, button_proc, 1, reinterpret_cast<DWORD_PTR>(this));
}

void Window::create_view() {
    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id = 0) {
        auto child = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style, 0, 0, 0, 0, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (id) controls.at(static_cast<std::size_t>(id)) = child;
        fonts.push_back(child);
        return child;
    };
    auto label = [&](const wchar_t* text) { return make(L"STATIC", text, SS_LEFT | SS_NOPREFIX); };
    auto button = [&](int id, const wchar_t* text) {
        auto child = make(L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW, id);
        style_button(child);
        return child;
    };
    auto dropdown = [&](int id) {
        auto child = make(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS, id);
        SetWindowSubclass(child, combo_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        // 系统默认会展开大量键盘动作。限制可见项，让编辑区在长列表打开时仍可辨认。
        SendMessageW(child, CB_SETMINVISIBLE, 7, 0);
        return child;
    };
    title = label(L"罗技游戏鼠标");
    summary = label(L"");
    battery = make(L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE | SS_NOPREFIX);
    battery_icon = make(L"STATIC", L"", 0);
    SetWindowSubclass(battery_icon, canvas_proc, 8, reinterpret_cast<DWORD_PTR>(this));
    const auto settings_button = button(settings_id, L"应用设置");
    const auto tooltip = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
                                         0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    auto add_tip = [&](HWND target, wchar_t* tip_text) {
        if (!tooltip) return;
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.hwnd = hwnd;
        tool.uId = reinterpret_cast<UINT_PTR>(target);
        tool.lpszText = tip_text;
        SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    };
    static wchar_t settings_tip[] = L"应用设置";
    add_tip(settings_button, settings_tip);
    device_label = label(L"设备连接");
    dropdown(device_id);
    profile_label = label(L"编辑配置");
    dropdown(profile_id);
    button(activate_id, L"设为生效配置");
    button(dpi_tab, L"DPI 设置");
    button(mapping_tab, L"按键映射");
    button(rate_tab, L"回报率");
    page_title = label(L"");
    page_hint = label(L"");

    dpi_track = make(L"STATIC", L"", SS_NOTIFY);
    SetWindowSubclass(dpi_track, canvas_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (unsigned i = 0; i < 5; ++i) {
        dpi_labels[i] = make(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX);
        dpi_states[i] = make(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX);
        dpi_fields[i] = make(L"STATIC", L"", SS_NOTIFY);
        SetWindowSubclass(dpi_fields[i], canvas_proc, 3 + i, reinterpret_cast<DWORD_PTR>(this));
        auto edit = make(L"EDIT", L"", WS_TABSTOP | ES_CENTER | ES_NUMBER | ES_AUTOHSCROLL,
                         dpi_value_first + static_cast<int>(i));
        SendMessageW(edit, EM_SETLIMITTEXT, 5, 0);
        SetWindowSubclass(edit, dpi_edit_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        const auto toggle_name = L"启用第 " + std::to_wstring(i + 1) + L" 档";
        // 草稿通过引用检查后才改变勾选状态，仍可用空格或辅助技术操作。
        const auto toggle = make(L"BUTTON", toggle_name.c_str(), WS_TABSTOP | BS_CHECKBOX,
                                 dpi_enable_first + static_cast<int>(i));
        style_checkbox(toggle, color);
    }
    dropdown(default_id);
    dropdown(shift_id);

    mouse_body = make(L"STATIC", L"", SS_NOTIFY);
    SetWindowSubclass(mouse_body, canvas_proc, 2, reinterpret_cast<DWORD_PTR>(this));
    for (unsigned i = 0; i < max_callouts; ++i)
        button(diagram_first + static_cast<int>(i), L"");
    button(top_view_id, L"俯视图");
    button(side_view_id, L"左侧视图");
    dropdown(slot_id);
    mapping_current = label(L"");
    mapping_preview = label(L"");
    dropdown(action_id);
    modifier_label = label(L"");
    for (unsigned i = 0; i < modifier_names.size(); ++i)
        button(modifier_first + static_cast<int>(i), modifier_names[i]);

    rate_current = make(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX);
    for (unsigned i = 0; i < 6; ++i) button(rate_first + static_cast<int>(i), L"");
    message = label(L"");
    button(reload_id, L"重新读取");
    button(discard_id, L"放弃草稿");
    button(restore_id, L"恢复备份");
    button(save_id, L"保存到鼠标");
    button(settings_back_id, L"返回鼠标配置");
    close_label = make(L"STATIC", L"关闭主窗口时", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX);
    combo(dropdown(close_action_id),
          {L"每次询问", L"隐藏到系统托盘", L"退出程序", L"最小化到任务栏并保留托盘图标"}, 0);
    const auto startup = make(L"BUTTON", L"登录 Windows 时自动启动", WS_TABSTOP | BS_AUTOCHECKBOX, startup_id);
    style_checkbox(startup, color);
    settings_notice = label(L"");
    evidence_label = make(L"STATIC", L"保存和恢复鼠标配置", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX);
    button(evidence_id, L"选择验证文件夹");
    evidence_help = label(L"只看鼠标配置可跳过。如需保存或恢复，可双击目录中的 prepare-validation.bat 按引导生成两份快照（.lghsnap）和 validation.txt，再选择所在文件夹。");
    evidence_status = label(L"");
    evidence_directory = make(L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);
    version_label = make(L"STATIC", (std::wstring(L"当前版本  v") + application_version).c_str(), SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX);
    button(check_update_id, L"检查更新");
    button(release_id, L"查看新版");
    static wchar_t repository_tip[] = L"GitHub 仓库";
    add_tip(button(repository_id, L"GitHub 仓库"), repository_tip);
    update_status = label(L"");
    style_checkbox(make(L"BUTTON", L"打开主界面时自动检查更新（每天最多一次）",
                        WS_TABSTOP | BS_AUTOCHECKBOX, auto_update_id), color);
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
    const auto small = make_font(13, FW_NORMAL);
    const auto large = make_font(27, FW_SEMIBOLD);
    const auto heading = make_font(20, FW_SEMIBOLD);
    const auto strong = make_font(15, FW_SEMIBOLD);
    for (auto child : fonts) {
        auto font = child == title ? large : child == page_title ? heading :
            child == device_label || child == profile_label || child == message ||
            child == mapping_current || child == mapping_preview || child == settings_notice ||
            child == evidence_status || child == evidence_directory || child == evidence_help || child == update_status ||
            std::find(dpi_labels.begin(), dpi_labels.end(), child) != dpi_labels.end() ||
            std::find(dpi_states.begin(), dpi_states.end(), child) != dpi_states.end() ? small : normal;
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (const auto id : {device_id, profile_id, default_id, shift_id, slot_id, action_id, close_action_id}) {
        SendMessageW(control(id), CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scale(row - 6));
        SendMessageW(control(id), CB_SETITEMHEIGHT, 0, scale(row));
    }
    for (auto font : {normal_font, small_font, title_font, heading_font, strong_font}) if (font) DeleteObject(font);
    normal_font = normal;
    small_font = small;
    title_font = large;
    heading_font = heading;
    strong_font = strong;
}

/**
 * 先提交整批子窗口坐标，再使父窗口和可见子窗口一起重绘。逐个同步绘制时，Win32 会在
 * 相邻窗口尚未移开前裁切更新区域，并可能把电量文字或按钮边框的旧像素复制到新位置。
 */
void Window::layout_view() {
    if (!title || updating_scrollbars) return;
    update_scrollbars();
    const ViewLayout view(*this);
    std::vector<std::pair<HWND, RECT>> positions;
    positions.reserve(fonts.size());
    auto position = [&](HWND child, int x, int y, int w, int h) {
        positions.emplace_back(child, view.pixels(*this, x, y, w, h));
    };
    auto move = [&](int id, int x, int y, int w, int h = row) { position(control(id), x, y, w, h); };
    const int inner = view.inner_left(), content_width = view.inner_width();

    position(title, view.left, 7, view.right - view.left - 146, 36);
    position(summary, view.left, 44, view.right - view.left - 48, 22);
    position(battery, view.right - 142, 12, 104, 28);
    position(battery_icon, view.right - 30, 12, 24, 28);
    move(settings_id, view.right - 36, 40, 36, 30);
    const int toolbar_width = view.right - view.left - 2 * gap;
    const int device_width = toolbar_width * 53 / 100;
    const int activate_width = std::clamp(toolbar_width * 22 / 100, 136, 200);
    const int profile_width = toolbar_width - device_width - activate_width;
    const int profile_x = view.left + device_width + gap;
    const int activate_x = view.right - activate_width;
    position(device_label, view.left, 82, device_width, 18);
    position(profile_label, profile_x, 82, profile_width, 18);
    move(device_id, view.left, 102, device_width, 225);
    // 收起时与配置控件共用一行，展开时为完整型号和连接方式留出空间。
    SendMessageW(control(device_id), CB_SETDROPPEDWIDTH, scale(std::max(410, device_width)), 0);
    move(profile_id, profile_x, 102, profile_width, 215);
    move(activate_id, activate_x, 102, activate_width);
    for (int i = 0; i < 3; ++i)
        move(dpi_tab + i, view.left + i * (108 + 4), nav_top, 108, 31);
    position(page_title, inner, showing_settings ? settings_top + 20 : panel_top + 14,
             showing_settings ? content_width - 150 : content_width, 28);
    move(settings_back_id, view.right - inset - 126, settings_top + 16, 126);
    position(close_label, inner, settings_top + 76, content_width - 328, row);
    move(close_action_id, inner + content_width - 316, settings_top + 76, 316, 188);
    move(startup_id, inner, startup_top, content_width);
    position(settings_notice, inner, settings_notice_top, content_width, settings_notice_height);
    constexpr int evidence_button_width = 154;
    position(evidence_label, inner, view.evidence_y, content_width - evidence_button_width - gap, row);
    move(evidence_id, view.right - inset - evidence_button_width, view.evidence_y, evidence_button_width);
    position(evidence_help, inner, view.evidence_y + row + gap, content_width, evidence_help_height);
    position(evidence_directory, inner, view.evidence_y + row + gap + evidence_help_height, content_width, evidence_directory_height);
    position(evidence_status, inner, view.evidence_status_y, content_width, evidence_status_height);
    const int updates_y = view.updates_y(), right = inner + content_width;
    constexpr int update_button_width = 96, repo_button_width = row;
    const int release_x = right - repo_button_width - gap - update_button_width;
    const int check_x = right - repo_button_width - (update_available ? 2 : 1) * (gap + update_button_width);
    const int full_actions_width = repo_button_width + 2 * (gap + update_button_width);
    position(version_label, inner, updates_y, content_width - full_actions_width - 10, row);
    move(check_update_id, check_x, updates_y, update_button_width);
    move(release_id, release_x, updates_y, update_button_width);
    move(repository_id, right - repo_button_width, updates_y, repo_button_width);
    position(update_status, inner, updates_y + row + gap, content_width, 22);
    move(auto_update_id, inner, updates_y + row + gap + 22, content_width);
    position(page_hint, inner, panel_top + 44, content_width, 22);

    const int extra = view.bottom - min_client_height;
    const int options_y = view.dpi_options_y();
    const int fields_y = view.dpi_fields_y();
    const int labels_y = view.dpi_labels_y();
    const int chart_y = content_top;
    // 将刻度读数与档位卡片之间的留白平分到边框内外，缩放时保留节点和引线的空间。
    const int chart_gap = 8 + std::min(extra / 20, 14);
    const int chart_bottom = view.dpi_card(0).top - chart_gap;
    constexpr int tick_caption_bottom = 27; // 从轴线到刻度读数区域底部的逻辑像素。
    dpi_axis_y = scale(chart_bottom - chart_y - chart_gap - tick_caption_bottom);
    position(dpi_track, inner, chart_y, content_width, chart_bottom - chart_y);

    const auto dc = GetDC(hwnd);
    const auto old_font = SelectObject(dc, normal_font);
    TEXTMETRICW metric{};
    GetTextMetricsW(dc, &metric);
    const auto edit_height = static_cast<int>(metric.tmHeight) + scale(2);
    constexpr int toggle_width = 42, field_inset = dpi_card_padding, inner_gap = 2;
    for (int i = 0; i < 5; ++i) {
        const auto card = view.dpi_card(i);
        const int x = card.left + field_inset, right = card.right - field_inset;
        const auto index = static_cast<std::size_t>(i);
        const int box_width = right - x - toggle_width - inner_gap;
        position(dpi_labels[index], x, labels_y, box_width, dpi_label_height);
        position(dpi_states[index], right - toggle_width, labels_y, toggle_width, dpi_label_height);
        position(dpi_fields[index], x, fields_y, box_width, row);
        auto box = view.pixels(*this, x + 4, fields_y, box_width - 8, row);
        // 单行 EDIT 只承载文本和光标，独立外框可让输入行垂直居中。
        box.top += std::max(0L, (box.bottom - box.top - edit_height) / 2);
        box.bottom = box.top + edit_height;
        positions.emplace_back(control(dpi_value_first + i), box);
        move(dpi_enable_first + i, right - toggle_width, fields_y, toggle_width);
    }
    SelectObject(dc, old_font);
    ReleaseDC(hwnd, dc);
    const int combo_width = (content_width - gap) / 2;
    move(default_id, inner, options_y, combo_width, 195);
    move(shift_id, inner + combo_width + gap, options_y, content_width - combo_width - gap, 195);

    const auto kind = diagram_kind(*this);
    const bool has_diagram = kind != DiagramKind::none;
    const bool has_views = has_diagram_views(kind);
    const int editor_gap = std::min(extra / 20, 12);
    // 为修饰键预留两行，避免切换动作时正在操作的下拉框移动。
    const int editor_height = 222 + editor_gap;
    const int mapping_width = std::min(content_width, 960);
    const int mapping_x = inner + (content_width - mapping_width) / 2;
    const int diagram_width = std::max(296, mapping_width * 52 / 100);
    const int body_height = view.panel_bottom() - inset - content_top;
    const int diagram_height = has_views ? std::min(body_height - quiet_row - gap, 336) : std::min(body_height, 360);
    const int mapping_height = std::max(diagram_height + (has_views ? quiet_row + gap : 0), editor_height);
    // 在页面说明下方的可用区域居中示意图和绑定表单。短窗口保留控件的最小间距。
    const int diagram_y = content_top + std::max(0, (body_height - mapping_height) / 2);
    const int switch_y = diagram_y + diagram_height + gap;
    position(mouse_body, mapping_x, diagram_y, diagram_width, diagram_height);
    const auto diagram = view.pixels(*this, mapping_x, diagram_y, diagram_width, diagram_height);
    const RECT area{0, 0, diagram.right - diagram.left, diagram.bottom - diagram.top};
    auto place_callouts = [&](std::span<const Callout> list) {
        for (const auto& item : list) {
            const auto left = diagram_point({item.label.left, item.label.top}, area).x + diagram.left;
            const auto right = diagram_point({item.label.right, item.label.bottom}, area).x + diagram.left;
            const auto center = diagram_point({0, (item.label.top + item.label.bottom) / 2}, area).y + diagram.top;
            const auto top = center - scale(quiet_row) / 2;
            positions.emplace_back(control(diagram_first + static_cast<int>(item.slot)),
                                   RECT{left, top, right, top + scale(quiet_row)});
        }
    };
    place_callouts(callouts(kind, mouse_view));
    layout_kind = kind;
    layout_mouse_view = mouse_view;
    constexpr int top_width = 86, side_width = 94;
    const int switch_x = mapping_x + (diagram_width - top_width - gap - side_width) / 2;
    move(top_view_id, switch_x, switch_y, top_width, quiet_row);
    move(side_view_id, switch_x + top_width + gap, switch_y, side_width, quiet_row);
    const int column_gap = mapping_width >= 800 ? 24 : 16;
    const int editor_width = has_diagram ? mapping_width - diagram_width - column_gap : std::min(460, content_width);
    const int editor_x = has_diagram ? mapping_x + diagram_width + column_gap : inner + (content_width - editor_width) / 2;
    const int form_offset = std::min((mapping_height - 138 - editor_gap) / 2, mapping_height - editor_height);
    const int editor_y = has_diagram ? diagram_y + form_offset : content_top + std::min(extra / 8, 32);
    move(slot_id, editor_x, editor_y, editor_width, 250);
    position(mapping_current, editor_x, editor_y + 40 + editor_gap, editor_width, 34);
    move(action_id, editor_x, editor_y + 76 + editor_gap, editor_width, 250);
    position(mapping_preview, editor_x, editor_y + 116 + editor_gap, editor_width, 19);
    position(modifier_label, editor_x, editor_y + 142 + editor_gap, editor_width, 19);
    const int modifier_total = editor_width - 3 * gap;
    for (int i = 0; i < 8; ++i) {
        const int column = i % 4;
        move(modifier_first + i, editor_x + column * gap + modifier_total * column / 4,
             editor_y + 162 + editor_gap + (i / 4) * (quiet_row + 4),
             modifier_total * (column + 1) / 4 - modifier_total * column / 4, quiet_row);
    }

    const int rates_y = view.rates_y();
    const int count = static_cast<int>(rates.size());
    const int rate_gap = 10, preferred_rate_width = 172;
    const int group_width = count > 0 ?
        std::min(content_width, count * preferred_rate_width + (count - 1) * rate_gap) : content_width;
    const int group_x = inner + (content_width - group_width) / 2;
    position(rate_current, group_x, rates_y, group_width, 24);
    if (count > 0) {
        // 档位组在大窗口居中并限制宽度，紧凑窗口再等比收窄。
        const int total = group_width - rate_gap * (count - 1);
        for (int i = 0; i < count; ++i)
            move(rate_first + i, group_x + rate_gap * i + total * i / count, rates_y + 34,
                 total * (i + 1) / count - total * i / count, rate_tile_height);
    }
    position(message, view.left, view.status_y(), view.right - view.left, view.status_height);
    const int actions_y = view.actions_y();
    constexpr int secondary_width = 112, restore_width = 116, save_width = 148;
    move(reload_id, view.left, actions_y, secondary_width);
    move(discard_id, view.left + secondary_width + gap, actions_y, secondary_width);
    move(restore_id, view.left + 2 * (secondary_width + gap), actions_y, restore_width);
    move(save_id, view.right - save_width, actions_y, save_width);

    constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;
    auto batch = BeginDeferWindowPos(static_cast<int>(positions.size()));
    for (const auto& [child, box] : positions) {
        if (!batch) break;
        batch = DeferWindowPos(batch, child, nullptr, box.left, box.top, box.right - box.left, box.bottom - box.top, flags);
    }
    if (!batch || !EndDeferWindowPos(batch)) {
        for (const auto& [child, box] : positions)
            SetWindowPos(child, nullptr, box.left, box.top, box.right - box.left, box.bottom - box.top, flags);
    }
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE);
}

void Window::paint_background(HDC dc) const {
    RECT client{};
    GetClientRect(hwnd, &client);
    fill(dc, client, color.bg);
    const ViewLayout view(*this);
    const int width = view.right - view.left;
    const int top = showing_settings ? settings_top : panel_top;
    const int settings_bottom = view.updates_y() + 2 * row + 22 + 3 * gap;
    int bottom = showing_settings ? settings_bottom : view.panel_bottom();
    if (!showing_settings && !draft) bottom = content_top + gap;
    else if (!showing_settings && page == Page::rate)
        bottom = view.rates_y() + (rates.empty() ? 24 : 34 + rate_tile_height) + inset;
    const auto panel = view.pixels(*this, view.left, top, width, bottom - top);
    if (!color.high_contrast) {
        auto shadow = panel;
        OffsetRect(&shadow, 0, scale(2));
        const auto shade = mix(color.bg, RGB(0, 0, 0), 28);
        rounded(dc, shadow, scale(surface_radius), shade, shade);
    }
    relief(dc, panel, scale(surface_radius), shows_dpi_page() ? color.dpi_panel : color.panel, color.divider, color);
    fill(dc, view.pixels(*this, view.left, header_divider, width, 1), color.divider);
    if (showing_settings) {
        for (const auto y : {settings_top + 61, startup_top - 14, view.evidence_y - 8, view.updates_y() - 8})
            fill(dc, view.pixels(*this, view.inner_left(), y, view.inner_width(), 1), color.divider);
    } else {
        fill(dc, view.pixels(*this, view.left, view.footer(), width, 1), color.divider);
        if (shows_dpi_page() && draft) {
            for (int i = 0; i < 5; ++i) {
                const auto card = view.dpi_card(i);
                const auto index = static_cast<unsigned>(i);
                rounded(dc, view.pixels(*this, card.left, card.top, card.right - card.left, card.bottom - card.top),
                        scale(8), dpi_card_surface(index), dpi_card_border(index));
            }
        }
    }
}

/** 滚动位置使用逻辑像素，调整窗口或切换缩放比例时保持相同的可见内容。 */
void Window::scroll_view(int bar, unsigned request) {
    SCROLLINFO info{sizeof(SCROLLINFO), SIF_ALL, 0, 0, 0, 0, 0};
    if (!GetScrollInfo(hwnd, bar, &info)) return;
    int next = info.nPos;
    switch (request) {
    case SB_LINEUP: next -= row; break;
    case SB_LINEDOWN: next += row; break;
    case SB_PAGEUP: next -= static_cast<int>(info.nPage); break;
    case SB_PAGEDOWN: next += static_cast<int>(info.nPage); break;
    case SB_TOP: next = info.nMin; break;
    case SB_BOTTOM: next = info.nMax; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: next = info.nTrackPos; break;
    default: return;
    }
    info.fMask = SIF_POS;
    info.nPos = next;
    auto& offset = bar == SB_VERT ? scroll_y : scroll_x;
    const auto position = SetScrollInfo(hwnd, bar, &info, TRUE);
    if (position == offset) return;
    offset = position;
    layout_view();
}

/** 用 Tab 导航时将焦点控件完整滚入工作区，下拉列表的弹出区域不参与计算。 */
void Window::reveal_focus(HWND child) {
    if (!child || GetParent(child) != hwnd) return;
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!(style & (WS_HSCROLL | WS_VSCROLL))) return;
    RECT box{}, client{};
    GetWindowRect(child, &box);
    MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&box), 2);
    GetClientRect(hwnd, &client);
    auto reveal = [&](int bar, int& offset, LONG start, LONG end, LONG edge) {
        const auto shift = start < 0 ? start : end > edge ? std::min(end - edge, start) : 0;
        if (shift) {
            const SCROLLINFO position{sizeof(SCROLLINFO), SIF_POS, 0, 0, 0,
                offset + MulDiv(shift, 96, static_cast<int>(dpi)) + (shift < 0 ? -gap : gap), 0};
            offset = SetScrollInfo(hwnd, bar, &position, TRUE);
        }
    };
    const int prior_x = scroll_x, prior_y = scroll_y;
    if (style & WS_HSCROLL) reveal(SB_HORZ, scroll_x, box.left, box.right, client.right);
    if (style & WS_VSCROLL) reveal(SB_VERT, scroll_y, box.top, box.bottom, client.bottom);
    if (prior_x != scroll_x || prior_y != scroll_y) layout_view();
}

/** 在状态区同时呈现操作结果、草稿提示和阻止写入的校验原因。 */
void Window::render_status() {
    if (!message) return;
    auto text = status;
    status_warning = tone == Tone::warning;
    if (!busy || preview_job || checking_profile) {
        const auto validation = validation_issue();
        const auto restriction = access_issue();
        status_warning |= !validation.empty() || (!restriction.empty() && backend.writes_enabled());
        if (dirty()) {
            if (tone == Tone::clean) text.clear();
            std::wstring change = L"草稿未保存";
            if (base && (sector != base->snapshot.active_sector || base->snapshot.mode != 1))
                change += L"，保存将启用配置 " + std::to_wstring(sector);
            text = text.empty() ? change : change + L"   ·   " + text;
        }
        const auto& detail = validation.empty() ? restriction : validation;
        if (!detail.empty()) {
            if (!text.empty()) text += L"\r\n";
            if (!validation.empty() && !restriction.empty()) text += restriction + L"\r\n";
            text += detail;
        }
    }
    put(message, text);
    const ViewLayout view(*this);
    const auto next = view.pixels(*this, view.left, view.status_y(), view.right - view.left, view.status_height);
    RECT prior{};
    GetWindowRect(message, &prior);
    MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&prior), 2);
    // 状态区行数变化时连同上方内容面板一起更新，避免为单行状态保留多行空白。
    if (!EqualRect(&next, &prior)) layout_view();
    InvalidateRect(message, nullptr, TRUE);
}

/**
 * 运行读数来自最新有效快照，编辑控件显示草稿，动作列表以验证记录和设备能力为界。
 * 更新原生控件也可能触发编辑通知，rendering 在刷新期间阻断这些通知进入草稿。
 */
void Window::render() {
    update_tray_tip();
    if (!title) return;
    rendering = true;
    const bool working = busy && !checking_profile;
    const auto issue = access_issue();
    const bool local = !working && draft && matches_latest();
    const bool editable = local && backend.writes_enabled();
    const bool editor = !showing_settings;
    const bool show_dpi = shows_dpi_page(), show_mapping = editor && page == Page::mapping,
               show_rate = editor && page == Page::rate;
    auto enable = [&](int id, bool on) { EnableWindow(control(id), on); };
    bool visibility_changed = false, relayout = false;
    auto visibility = [&](HWND child, bool visible) {
        if (visible == ((GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0)) return;
        ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE);
        visibility_changed = true;
    };
    auto show = [&](int id, bool visible) { visibility(control(id), visible); };
    const auto* live = fresh && selected ? &devices.at(*selected).snapshot : nullptr;
    put(title, base ? widen(mouse_display_name(base->snapshot.identity)) : L"罗技游戏鼠标");
    std::wstring info;
    if (live) {
        const auto profile = live->mode == 1 && live->active_sector ? L"生效配置 " + std::to_wstring(live->active_sector) :
                             live->mode == 2 ? L"主机模式" : L"板载状态未报告";
        const auto current = live_preview ? live_preview->value : live->current_dpi;
        const auto dpi_info = unverified_preview ? L"DPI 待核实" : current ?
            (live_preview ? L"预览 " : L"") + std::to_wstring(current) + L" DPI" : L"DPI 未报告";
        info = L"已连接   ·   " + profile + L"   ·   " + dpi_info + L"   ·   回报率 " +
               format_rate(live->rate_ms ? 1000u / live->rate_ms : 0);
    } else info = working ? L"正在读取连接状态" : base ? L"连接或运行状态待核实" : L"鼠标未连接";
    put(summary, info);
    const auto charge = live ? devices.at(*selected).battery : std::nullopt;
    visibility(battery, charge.has_value());
    visibility(battery_icon, charge.has_value());
    if (charge) {
        put(battery, std::to_wstring(charge->percent) + (charge->charging ? L"% 充电中" : L"%"));
        InvalidateRect(battery_icon, nullptr, FALSE);
    }
    std::vector<std::wstring> device_names, profile_names;
    for (const auto& device : devices) {
        const auto& snapshot = device.snapshot;
        auto name = widen(mouse_display_name(snapshot.identity)) +
                    L" · " + (snapshot.connection == Connection::wired ? L"USB" : L"接收器");
        if (devices.size() > 1) name = std::to_wstring(device_names.size() + 1) + L". " + name;
        device_names.push_back(std::move(name));
    }
    combo(control(device_id), device_names, selected ? static_cast<int>(*selected) : -1);
    show(device_id, editor);
    for (auto child : {device_label, profile_label, page_hint, message}) visibility(child, editor);
    for (int id : {profile_id, activate_id, dpi_tab, mapping_tab, rate_tab,
                   reload_id, discard_id, restore_id, save_id})
        show(id, editor);
    for (int id : {settings_back_id, close_action_id, startup_id, evidence_id, check_update_id, repository_id, auto_update_id})
        show(id, showing_settings);
    for (const auto child : {close_label, evidence_label, evidence_help, evidence_status, version_label, update_status})
        visibility(child, showing_settings);
    put(control(settings_id), update_available ? L"应用设置（有新版）" : L"应用设置");
    for (const auto& [child, visible] : {std::pair{evidence_directory, !evidence_path.empty()},
                                        std::pair{control(release_id), update_available},
                                        std::pair{settings_notice, !startup_enabled || !settings_error.empty()}}) {
        const bool show_in_settings = showing_settings && visible;
        relayout |= show_in_settings != ((GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0);
        visibility(child, show_in_settings);
    }
    if (showing_settings) {
        enable(check_update_id, !pending_update.valid());
        SendMessageW(control(auto_update_id), BM_SETCHECK, updates.automatic ? BST_CHECKED : BST_UNCHECKED, 0);
        put(update_status, !update_message.empty() ? update_message : update_available ?
            L"发现新版本 " + updates.latest_tag + L"，可前往发布页下载。" :
            updates.latest_tag.empty() ? L"从 GitHub 检查新版。" : L"上次查到的发布版本为 " + updates.latest_tag + L"。");
        const auto choice = std::find(close_actions.begin(), close_actions.end(), close_action);
        SendMessageW(control(close_action_id), CB_SETCURSEL, static_cast<WPARAM>(choice - close_actions.begin()), 0);
        SendMessageW(control(startup_id), BM_SETCHECK, startup_enabled.value_or(false) ? BST_CHECKED : BST_UNCHECKED, 0);
        enable(startup_id, startup_enabled.has_value());
        put(settings_notice, settings_error.empty() && !startup_enabled ?
            L"无法读取 Windows 启动项。" : settings_error);
        put(evidence_directory, evidence_path.wstring());
        const auto evidence_info = [&]() -> std::wstring {
            if (!backend.writes_enabled()) return L"此构建为只读模式。";
            if (importing_evidence) return L"正在检查所选文件是否适用于这只鼠标……";
            if (!evidence_import_error.empty()) return evidence_import_error;
            if (!evidence_note.empty()) return evidence_note;
            if (!evidence) return L"尚未载入验证文件。";
            if (!base) return L"已载入。连接鼠标后将检查文件是否适用。";
            return evidence_matches() ? L"已载入，适用于当前鼠标。" :
                L"文件与当前鼠标、固件或配置格式不匹配。";
        };
        put(evidence_status, evidence_info());
    }
    for (auto p : profiles) {
        const bool active = live && live->mode == 1 && p == live->active_sector;
        profile_names.push_back(L"配置 " + std::to_wstring(p) + (active ? L" · 生效" : L""));
    }
    if (draft && issue.empty()) {
        if (unused_profile()) profile_names.emplace_back(L"新增配置…");
        if (profiles.size() > 1) profile_names.emplace_back(L"删除配置…");
    }
    const auto selected_profile = std::find(profiles.begin(), profiles.end(), sector);
    combo(control(profile_id), profile_names, selected_profile == profiles.end() ? -1 : static_cast<int>(selected_profile - profiles.begin()));
    enable(device_id, !working && !device_names.empty());
    enable(profile_id, !working && profile_names.size() > 1 && matches_latest());
    enable(evidence_id, !working && backend.writes_enabled());
    put(control(evidence_id), evidence_path.empty() ? L"选择验证文件夹" : L"更换验证文件夹");
    put(control(activate_id), draft && draft->activate_profile ? L"取消配置切换" : L"设为生效配置");
    enable(activate_id, editable && (base->snapshot.mode != 1 || sector != base->snapshot.active_sector));

    put(page_title, showing_settings ? L"应用设置" :
        show_dpi ? L"DPI 灵敏度" : show_mapping ? L"普通层按键映射" : L"回报率");
    const auto map_kind = diagram_kind(*this);
    if (photo_kind != DiagramKind::none && map_kind != photo_kind) release_photos();
    const auto physical = show_mapping && draft ? physical_buttons(*this) : std::span<const wchar_t* const>{};
    if (!draft) {
        put(page_hint, working ? L"正在读取板载配置……" : !base ? L"连接或唤醒鼠标后，点击「重新读取」。" :
            L"读取有效的板载配置后，即可查看此页设置。");
    } else if (show_dpi) {
        std::wstring hint = L"拖动节点或输入数值可调整档位。保存后写入板载配置。";
        if (base->snapshot.caps.dpi_values.empty()) hint = L"设备没有报告可用的 DPI 能力。";
        else if (!backend.writes_enabled()) hint = L"查看各档灵敏度、默认档位和 Shift 档位。";
        else if (preview_blocked) hint = L"实时试用暂不可用。重新读取后可再试。";
        else if (issue.empty()) hint = L"点击档位可实时试用。拖动节点或输入数值可调整 DPI。";
        put(page_hint, hint);
    } else if (show_mapping) {
        put(page_hint, map_kind != DiagramKind::none
            ? L"点击左侧按键或从下拉列表选择要修改的按键。"
            : (!physical.empty() ? L"从下拉列表选择物理按键与当前绑定。" : L"从下拉列表选择板载槽位与当前功能。"));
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
        visibility(dpi_states[i], visible);
        visibility(dpi_fields[i], visible);
        show(edit_id, visible);
        show(toggle_id, visible);
        if (!draft || !show_dpi) continue;
        const bool enabled = draft->dpi.values[i] != 0;
        const auto index = std::to_wstring(i + 1);
        put(dpi_labels[i], L"第 " + index + L" 档");
        put(dpi_states[i], !dpi_valid[i] ? L"无效" : !enabled ? L"已禁用" :
            applied == i ? (live_preview ? L"试用" : L"生效") : draft->active_dpi == i ? L"待应用" : L"");
        put(control(edit_id), dpi_text[i]);
        SendMessageW(control(toggle_id), BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(control(edit_id), EM_SETREADONLY, !can_dpi, 0);
        enable(edit_id, enabled);
        InvalidateRect(dpi_fields[i], nullptr, FALSE);
        enable(toggle_id, can_dpi);
        if (!enabled) continue;
        const auto item = static_cast<int>(dpi_slots.size());
        const auto text = L"第 " + index + L" 档  /  " + std::to_wstring(draft->dpi.values[i]) + L" DPI";
        defaults.push_back(L"默认档位   ·   " + text);
        shifts.push_back(L"Shift 档位   ·   " + text);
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

    const bool mapping = show_mapping && draft.has_value(), diagram = mapping && map_kind != DiagramKind::none;
    const bool has_views = diagram && has_diagram_views(map_kind);
    // 切换鼠标后，同一槽号可能在另一视图，也可能超过新鼠标的键数。
    if (mapping && slot >= draft->original.buttons.size()) slot = 0;
    if (diagram) mouse_view = has_views ? view_for_slot(map_kind, slot) : MouseView::top;
    visibility(mouse_body, diagram);
    show(top_view_id, has_views);
    show(side_view_id, has_views);
    for (unsigned i = 0; i < max_callouts; ++i) {
        const int id = diagram_first + static_cast<int>(i);
        const bool visible = diagram && callout_visible(map_kind, mouse_view, i);
        show(id, visible);
        if (visible) {
            put(control(id), callout_label(*this, map_kind, i));
            enable(id, !working);
        }
    }
    for (auto child : {mapping_current, mapping_preview}) visibility(child, mapping);
    show(slot_id, mapping);
    show(action_id, mapping);
    bool modifiers = false;
    if (mapping) {
        const auto& original = draft->original.buttons;
        std::vector<std::wstring> slot_names;
        for (unsigned i = 0; i < original.size(); ++i) {
            const auto prefix = i < physical.size()
                ? std::wstring(physical[i])
                : L"槽位 " + std::to_wstring(i);
            const auto edited = draft->buttons.contains(i) ? L" · 已改" : L"";
            slot_names.push_back(prefix + L" · " + action_name(original.at(i)) + edited);
        }
        combo(control(slot_id), slot_names, static_cast<int>(slot));
        enable(slot_id, !working);
        const bool writable = editable && slot != 0 && evidence_matches() &&
            std::find(evidence->verified_buttons.begin(), evidence->verified_buttons.end(), slot) != evidence->verified_buttons.end();
        const auto change = draft->buttons.find(slot);
        const auto pending = change == draft->buttons.end() ? original.at(slot) : std::optional<Action>(change->second);
        put(mapping_current, L"设备绑定 · " + action_name(original.at(slot)));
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
        put(mapping_preview, slot == 0 ? L"原左键受保护" : change == draft->buttons.end() ?
            L"沿用设备绑定" : modifiers && selected_action > 0 ? L"草稿绑定将在保存后生效" : L"草稿绑定 · " + action_name(pending));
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
        relayout = true;
    }
    visibility(rate_current, show_rate && draft);
    if (draft) put(rate_current, L"配置 " + std::to_wstring(sector) + L" 已存   " + format_rate(draft->original.rate_hz) +
        (draft->rate_hz != draft->original.rate_hz ? L"     /     草稿   " + format_rate(draft->rate_hz) :
         rates.empty() ? L"（设备未报告可选档位）" : L""));
    for (int i = 0; i < 6; ++i) {
        const auto index = static_cast<std::size_t>(i);
        show(rate_first + i, show_rate && draft && index < rates.size());
        enable(rate_first + i, editable && index < rates.size());
        if (index < rates.size()) put(control(rate_first + i), format_rate(rates[index]));
    }
    const bool can_finish = (!working || preview_job) && !after_preview;
    enable(reload_id, can_finish);
    enable(discard_id, can_finish && (dirty() || live_preview || unverified_preview));
    enable(restore_id, !working && sector && (draft || damaged) && issue.empty());
    enable(save_id, can_finish && draft && base && backend.writes_enabled() && issue.empty() &&
                   validation_issue().empty() && dirty());
    render_status();
    if (relayout || (show_mapping && (visibility_changed || map_kind != layout_kind || mouse_view != layout_mouse_view))) layout_view();
    else if (visibility_changed) RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE);
    else {
        if (show_dpi && draft) {
            const ViewLayout view(*this);
            for (int i = 0; i < 5; ++i) {
                const auto card = view.dpi_card(i);
                const auto rect = view.pixels(*this, card.left, card.top, card.right - card.left, card.bottom - card.top);
                InvalidateRect(hwnd, &rect, FALSE);
            }
        }
        for (auto child : controls)
            if (child && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) InvalidateRect(child, nullptr, FALSE);
    }
    rendering = false;
}

/** 板载写入来自显式保存或恢复。数值输入和标尺共用同一个待应用档位。 */
void Window::input(int id, int notification) {
    if (rendering || modal || id < device_id || id >= static_cast<int>(controls.size()) ||
        !control(id) || !IsWindowEnabled(control(id))) return;
    if ((id == settings_id || id == settings_back_id) && notification == BN_CLICKED) {
        showing_settings = id == settings_id && !showing_settings;
        settings_error.clear();
        if (showing_settings) {
            startup_enabled = backend.startup_enabled();
            check_update(false);
        }
        render();
        layout_view();
        const auto next = control(showing_settings ? close_action_id : settings_id);
        SetFocus(next);
        reveal_focus(next);
        return;
    }
    if (showing_settings) {
        if (id == check_update_id && notification == BN_CLICKED) {
            check_update(true);
        } else if ((id == repository_id || (id == release_id && update_available)) && notification == BN_CLICKED) {
            auto url = std::wstring(repository_url);
            if (id == release_id) url += L"/releases/tag/" + updates.latest_tag;
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
                update_message = L"无法打开浏览器，请访问 github.com/REEEEEAAAAAL/lg-hub-lite。";
                render();
            }
        } else if (id == auto_update_id && notification == BN_CLICKED) {
            const bool enabled = SendMessageW(control(id), BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (backend.set_automatic_updates(enabled)) {
                settings_error.clear();
                updates.automatic = enabled;
                if (enabled) check_update(false);
            } else settings_error = L"无法保存自动检查更新设置，请重试。";
            render();
        } else if (id == evidence_id && notification == BN_CLICKED) {
            choose_evidence();
        } else if (id == close_action_id && notification == CBN_SELENDOK) {
            const auto selected_action = selection(control(id));
            if (selected_action < 0 || selected_action >= static_cast<int>(close_actions.size())) return;
            const auto action = close_actions[static_cast<std::size_t>(selected_action)];
            if (backend.remember_close(action)) {
                close_action = action;
                settings_error.clear();
            } else settings_error = L"无法保存关闭方式，请重试。";
            render();
        } else if (id == startup_id && notification == BN_CLICKED) {
            const bool enabled = SendMessageW(control(id), BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (backend.set_startup(enabled)) {
                startup_enabled = enabled;
                settings_error.clear();
            } else settings_error = L"无法更新 Windows 启动项，请重试。";
            render();
        }
        return;
    }
    if (id >= dpi_tab && id <= rate_tab && notification == BN_CLICKED) {
        if (page == Page::mapping) {
            for (auto combo_id : {slot_id, action_id})
                SendMessageW(control(combo_id), CB_SHOWDROPDOWN, FALSE, 0);
        } else if (page == Page::dpi) {
            for (auto combo_id : {default_id, shift_id})
                SendMessageW(control(combo_id), CB_SHOWDROPDOWN, FALSE, 0);
        }
        page = static_cast<Page>(id - dpi_tab);
        render();
        return;
    }
    if (notification == BN_CLICKED) {
        switch (id) {
        case reload_id: read(); return;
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
        else if (id == slot_id) {
            slot = static_cast<unsigned>(pos);
        }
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
        else if (id >= diagram_first && id < diagram_first + static_cast<int>(max_callouts)) {
            select_mapping(static_cast<unsigned>(id - diagram_first));
            return;
        } else if (id == top_view_id || id == side_view_id) {
            mouse_view = id == top_view_id ? MouseView::top : MouseView::side;
            const auto kind = diagram_kind(*this);
            if (has_diagram_views(kind) && !callout_visible(kind, mouse_view, slot)) slot = callouts(kind, mouse_view).front().slot;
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
            const bool shift_uses_slot = layout(base->snapshot).dpi_shift && draft->dpi.shift_index == i;
            if (value && (draft->dpi.default_index == i || shift_uses_slot || draft->active_dpi == i)) {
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
    if (draft && !draft->dpi.values.at(index)) return color.disabled;
    return color.high_contrast ? color.text : dpi_colors.at(index);
}

/** 当前在设备上生效或试用的档位卡片抬高青绿底色与边框，其余档位保持低对比分组面。 */
COLORREF Window::dpi_card_surface(unsigned index) const {
    if (!color.high_contrast && applied_dpi_slot() == index)
        return mix(color.dpi_card, color.accent, 9);
    return color.dpi_card;
}

COLORREF Window::dpi_card_border(unsigned index) const {
    if (color.high_contrast) return color.border;
    if (applied_dpi_slot() == index) return mix(color.dpi_card, color.accent, 52);
    return color.divider;
}

/** 统一绘制选中、禁用和焦点状态，同时保留原生按钮与列表的交互。 */
void Window::draw_item(const DRAWITEMSTRUCT& item, const Palette& palette, ButtonRole role) const {
    const auto dc = item.hDC;
    auto rect = item.rcItem;
    const auto id = static_cast<int>(item.CtlID);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0 || !IsWindowEnabled(item.hwndItem);
    const bool button = item.CtlType == ODT_BUTTON;
    const bool save = button && id == save_id;
    const bool primary = (save || role == ButtonRole::primary) && !disabled;
    const bool danger = button && role == ButtonRole::danger && !disabled && !palette.high_contrast;
    const bool secondary_action = button && (id == reload_id || id == discard_id || id == restore_id);
    const bool view_switch = button && (id == top_view_id || id == side_view_id);
    const bool tab = button && id >= dpi_tab && id <= rate_tab;
    const bool gear = button && id == settings_id;
    const bool in_panel = button && (id == evidence_id || (id >= top_view_id && !gear));
    const bool rate = button && id >= rate_first && id < rate_first + static_cast<int>(rates.size());
    const bool hot = !disabled && item.hwndItem == hovered;
    const bool pressed = button && !disabled && (item.itemState & ODS_SELECTED);
    const bool focused = (item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS;
    const bool closed_combo = !button && (item.itemState & ODS_COMBOBOXEDIT);
    bool selected_item = !button && (item.itemState & ODS_SELECTED);
    std::wstring label;
    if (!button) {
        if (item.itemID != static_cast<UINT>(-1)) {
            const auto size = SendMessageW(item.hwndItem, CB_GETLBTEXTLEN, item.itemID, 0);
            if (size >= 0) {
                label.resize(static_cast<std::size_t>(size) + 1);
                SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, reinterpret_cast<LPARAM>(label.data()));
                label.resize(static_cast<std::size_t>(size));
            }
        } else if (id == profile_id) label = L"无可用配置";
        else if (id == device_id) label = busy && !checking_profile ? L"正在读取…" :
            devices.empty() ? L"无可用设备" : L"选择设备";
    } else {
        label.resize(static_cast<std::size_t>(GetWindowTextLengthW(item.hwndItem)) + 1);
        label.resize(static_cast<std::size_t>(GetWindowTextW(item.hwndItem, label.data(), static_cast<int>(label.size()))));
        selected_item = (gear && showing_settings) || id == dpi_tab + static_cast<int>(page) ||
            (id == top_view_id && mouse_view == MouseView::top) || (id == side_view_id && mouse_view == MouseView::side) ||
            (id >= diagram_first && id < diagram_first + static_cast<int>(max_callouts) && id == diagram_first + static_cast<int>(slot)) ||
            (draft && rate && id < rate_first + static_cast<int>(rates.size()) &&
             rates.at(static_cast<std::size_t>(id - rate_first)) == draft->rate_hz) ||
            (id >= modifier_first && id < modifier_first + 8 && label.starts_with(L"✓"));
    }

    const bool diagram_label = id >= diagram_first && id < diagram_first + static_cast<int>(max_callouts);
    const auto surface = diagram_label ? palette.plot : in_panel ? palette.panel : palette.bg;
    auto foreground = disabled ? closed_combo && item.itemID != static_cast<UINT>(-1) ? palette.secondary :
        palette.disabled : palette.text;
    if (gear) {
        fill(dc, rect, surface);
        const auto face = selected_item && palette.high_contrast ? palette.accent :
            pressed ? palette.pressed : hot ? palette.hover : selected_item ? palette.accent_bg : palette.field;
        const auto border = selected_item || focused ? palette.accent : hot ? palette.secondary : palette.border;
        rounded(dc, rect, scale(control_radius), face, border);
        // 按 DPI 绘制八齿轮廓和中心孔。Button 的原生名称仍可供辅助技术读取。
        const auto x = (rect.left + rect.right) / 2, y = (rect.top + rect.bottom) / 2;
        POINT teeth[32]{};
        constexpr double angles[]{-0.39, -0.20, 0.20, 0.39};
        for (int i = 0; i < 32; ++i) {
            const auto angle = i / 4 * (3.141592653589793 / 4) + angles[i % 4];
            const auto radius = scale(i % 4 == 1 || i % 4 == 2 ? 10 : 7);
            teeth[i] = {x + std::lround(radius * std::cos(angle)), y + std::lround(radius * std::sin(angle))};
        }
        const auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
        const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, selected_item ? (palette.high_contrast ? palette.on_accent : palette.accent) : palette.text);
        Polygon(dc, teeth, static_cast<int>(std::size(teeth)));
        SetDCBrushColor(dc, face);
        const auto hole = scale(4);
        Ellipse(dc, x - hole, y - hole, x + hole, y + hole);
        if (update_available) {
            SetDCBrushColor(dc, palette.accent);
            Ellipse(dc, rect.right - scale(10), scale(3), rect.right - scale(3), scale(10));
        }
        SelectObject(dc, brush);
        SelectObject(dc, pen);
    } else if (view_switch || tab) {
        fill(dc, rect, surface);
        if (selected_item || hot || pressed) {
            const auto face = selected_item && palette.high_contrast ? palette.accent :
                selected_item ? mix(palette.accent_bg, palette.accent, pressed ? 16 : hot ? 8 : 0) :
                pressed ? palette.pressed : palette.hover;
            rounded(dc, rect, scale(control_radius), face, !selected_item && palette.high_contrast ? palette.border : face);
        }
        foreground = selected_item ? (palette.high_contrast ? palette.on_accent : palette.accent) :
                     hot ? palette.text : palette.secondary;
    } else if (button) {
        fill(dc, rect, surface);
        constexpr COLORREF danger_accent = RGB(232, 114, 120);
        const auto secondary_border = palette.high_contrast ? palette.border : mix(palette.divider, palette.border, 65);
        const auto primary_face = palette.high_contrast ? palette.accent :
            pressed ? mix(palette.accent, palette.on_accent, 17) : hot ? mix(palette.accent, palette.text, 15) : palette.accent;
        const auto danger_face = pressed ? mix(palette.pressed, danger_accent, 20) :
            hot ? mix(surface, danger_accent, 20) : mix(surface, danger_accent, 7);
        const auto danger_border = pressed || hot ? danger_accent : mix(palette.divider, danger_accent, 52);
        const auto face = primary ? primary_face : (selected_item && !disabled && palette.high_contrast) ? palette.accent :
            disabled ? surface : danger ? danger_face :
            pressed ? palette.pressed : selected_item && hot ? mix(palette.accent_bg, palette.accent, 8) :
            selected_item ? palette.accent_bg : hot ? palette.hover : secondary_action ? surface : palette.raised;
        const auto border = disabled ? (palette.high_contrast ? palette.disabled : palette.divider) :
            primary && pressed ? palette.on_accent :
            primary && hot ? palette.text : primary || selected_item || focused || (hot && palette.high_contrast) ? palette.accent :
            danger ? danger_border :
            hot ? palette.secondary : secondary_action ? secondary_border : diagram_label ? palette.divider : palette.border;
        if (disabled || diagram_label || secondary_action || danger)
            rounded(dc, rect, scale(control_radius), face, border);
        else relief(dc, rect, scale(control_radius), face, border, palette, pressed);
        if (primary || (selected_item && !disabled && palette.high_contrast)) foreground = palette.on_accent;
        else if (selected_item && !disabled) foreground = palette.accent;
        else if (danger) foreground = hot || focused ? palette.text : RGB(245, 162, 166);
        if (!disabled && secondary_action) foreground = hot || focused ? palette.text : palette.secondary;
    } else if (!closed_combo) {
        fill(dc, rect, selected_item ? palette.accent : palette.field);
        if (selected_item) foreground = palette.on_accent;
    }

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, foreground);
    const auto font = rate ? heading_font : save || role == ButtonRole::primary || (tab && selected_item) ? strong_font :
        view_switch || (id >= modifier_first && id < modifier_first + 8) ? small_font : normal_font;
    const auto old_font = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    auto text_rect = rect;
    InflateRect(&text_rect, -scale(button ? 3 : 10), -scale(2));
    if (rate) {
        const auto hz = rates.at(static_cast<std::size_t>(id - rate_first));
        const auto mid = (rect.top + rect.bottom) / 2;
        text_rect.bottom = mid + scale(4);
        DrawTextW(dc, label.c_str(), -1, &text_rect, DT_SINGLELINE | DT_CENTER | DT_BOTTOM | DT_NOPREFIX);
        text_rect.top = mid + scale(5);
        text_rect.bottom = rect.bottom;
        SelectObject(dc, small_font);
        SetTextColor(dc, selected_item && !disabled ? foreground : disabled ? palette.disabled : palette.secondary);
        const auto period = std::to_wstring(1000 / hz) + L" ms";
        DrawTextW(dc, period.c_str(), -1, &text_rect, DT_SINGLELINE | DT_CENTER | DT_NOPREFIX);
        // 选中的周期另有短线标识，只读或系统高对比度下也可辨认。
        if (selected_item)
            fill(dc, {rect.left + scale(12), rect.bottom - scale(3), rect.right - scale(12), rect.bottom - scale(1)},
                 disabled && palette.high_contrast ? palette.text : palette.accent);
    } else if (id == repository_id) {
        paint_github_icon(dc, rect, foreground, scale(24));
    } else if (!gear)
        DrawTextW(dc, label.c_str(), -1, &text_rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                  (button ? DT_CENTER : DT_LEFT));
    if (focused) {
        InflateRect(&rect, -scale(3), -scale(3));
        DrawFocusRect(dc, &rect);
    }
    SelectObject(dc, old_font);
}

/** 数值标签、节点和命中共用分段坐标。外圈标记编辑选择，实心标记已读回的运行档位。 */
void Window::paint_marker_track(HWND canvas, HDC dc) {
    RECT rect{};
    GetClientRect(canvas, &rect);
    const auto plot = color.dpi_plot;
    fill(dc, rect, color.dpi_panel);
    relief(dc, rect, scale(8), plot, color.divider, color, true);
    const auto track = axis(*this, canvas);
    if (!track) return;
    auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto old_font = SelectObject(dc, small_font);
    const int y = dpi_axis_y;
    const auto markers = dpi_markers(*this, canvas, *track);
    rounded(dc, {track->left, y - scale(2), track->right + 1, y + scale(2)}, scale(2), color.border, color.border);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color.secondary);
    const auto& caps = base->snapshot.caps;
    // 低 DPI 段只画读数刻度。压缩段在起点、中点和终点之间等距细分，
    // 所有刻线共用同一笔宽和高度；窗口变窄时减少细分数量。
    const auto tick_color = color.high_contrast ? color.text : mix(color.border, color.secondary, 32);
    const auto tick_width = scale(2);
    const auto tick = [&](int x) {
        const auto left = x - tick_width / 2;
        fill(dc, {left, y - scale(5), left + tick_width, y + scale(5)}, tick_color);
    };
    const auto high_midpoint = (track->pivot + track->high) / 2;
    auto left_tick = track->to_x(snap_dpi(caps, track->pivot));
    for (const auto limit : {high_midpoint, track->high}) {
        const auto right_tick = track->to_x(snap_dpi(caps, limit));
        const auto divisions = std::max(1, MulDiv(right_tick - left_tick, 1, scale(12)));
        for (int i = 1; i < divisions; ++i)
            tick(left_tick + MulDiv(i, right_tick - left_tick, divisions));
        left_tick = right_tick;
    }
    std::vector<std::uint16_t> labels;
    for (auto target : {track->low, 1000.0, 2000.0, 3000.0, track->pivot,
                        high_midpoint, track->high}) {
        if (target < track->low || target > track->high) continue;
        const auto value = snap_dpi(caps, target);
        if (std::find(labels.begin(), labels.end(), value) != labels.end()) continue;
        labels.push_back(value);
    }
    std::sort(labels.begin(), labels.end());
    int previous = track->left - scale(52);
    for (const auto value : labels) {
        const auto x = track->to_x(value);
        tick(x);
        if (x - previous < scale(52) || (x != track->right && track->right - x < scale(52) && value != labels.front()))
            continue;
        previous = x;
        RECT text{x - scale(36), y + scale(10), x + scale(36), rect.bottom};
        DrawTextW(dc, std::to_wstring(value).c_str(), -1, &text, DT_SINGLELINE | DT_CENTER | DT_NOPREFIX);
    }
    const auto applied = applied_dpi_slot();
    for (const auto& point : markers) {
        const auto center = (point.label.left + point.label.right) / 2;
        const auto tint = dpi_tint(point.slot);
        const auto ink = point.slot == marker || color.high_contrast ? tint : mix(plot, tint, 81);
        // 拐点始终低于所有档位框；即使多个节点重合，引线也不会穿过别的标签。
        const auto elbow = y - scale(12);
        line(dc, point.x, y, center, elbow, ink);
        line(dc, center, elbow, center, point.label.bottom - 1, ink);
    }
    for (const auto& point : markers) {
        auto label = point.label;
        const auto tint = dpi_tint(point.slot);
        const auto text = std::to_wstring(point.slot + 1) + L" · " + std::to_wstring(draft->dpi.values[point.slot]);
        const bool active = marker == point.slot;
        const auto face = color.high_contrast ? plot : mix(plot, tint, active ? 19 : 11);
        const auto edge = color.high_contrast ? color.text : mix(plot, tint, 50);
        rounded(dc, label, scale(5), face, active ? tint : edge);
        SelectObject(dc, active ? strong_font : normal_font);
        SetTextColor(dc, tint);
        DrawTextW(dc, text.c_str(), -1, &label, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    }
    for (bool selected_marker : {false, true}) {
        for (const auto& point : markers) {
            if ((marker == point.slot) != selected_marker) continue;
            const auto tint = dpi_tint(point.slot);
            if (selected_marker) {
                const auto ring = scale(9);
                SetDCPenColor(dc, tint);
                SetDCBrushColor(dc, plot);
                Ellipse(dc, point.x - ring, y - ring, point.x + ring + 1, y + ring + 1);
            }
            SetDCPenColor(dc, tint);
            // 未生效的节点保留深色中心，实心仍只表示设备读回的档位。
            SetDCBrushColor(dc, applied == point.slot ? tint :
                            color.high_contrast ? plot : mix(plot, tint, 20));
            const auto radius = scale(5);
            Ellipse(dc, point.x - radius, y - radius, point.x + radius + 1, y + radius + 1);
        }
    }
    SelectObject(dc, old_font);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}

/** 电池从左向右显示实际电量，充电时在图标内叠加闪电。 */
void Window::paint_battery(HWND canvas, HDC dc) const {
    RECT area{};
    GetClientRect(canvas, &area);
    fill(dc, area, color.bg);
    const auto y = area.bottom / 2;
    const RECT body{0, y - scale(6), area.right - scale(3), y + scale(6)};
    const auto middle = (body.left + body.right) / 2;
    fill(dc, {body.right, y - scale(2), area.right, y + scale(2)}, color.secondary);
    SetDCBrushColor(dc, color.secondary);
    FrameRect(dc, &body, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if (!fresh || !selected) return;
    const auto& charge = devices.at(*selected).battery;
    if (!charge) return;
    auto level = body;
    InflateRect(&level, -scale(2), -scale(2));
    level.right = level.left + MulDiv(level.right - level.left, static_cast<int>(charge->percent), 100);
    fill(dc, level, charge->percent <= 15 && !charge->charging ? color.warning : color.ok);
    if (!charge->charging) return;
    const POINT bolt[]{{middle + scale(2), y - scale(5)}, {middle - scale(4), y + scale(1)},
                       {middle, y + scale(1)}, {middle - scale(1), y + scale(5)},
                       {middle + scale(5), y - scale(1)}, {middle + scale(1), y - scale(1)}};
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
    const auto kind = diagram_kind(*this);
    if (kind != photo_kind) release_photos();
    photo_kind = kind;
    if (!has_diagram_views(kind)) return nullptr;
    const auto index = static_cast<std::size_t>(mouse_view);
    const int resource = static_cast<int>(kind) + static_cast<int>(index);
    auto& photo = photos.at(index);
    if (!photo) photo = static_cast<HBITMAP>(LoadImageW(instance, MAKEINTRESOURCEW(resource),
                                                       IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
    return photo;
}

/** 使用和绘制相同的示意图坐标，窗口大小或 DPI 变化后热点仍贴在按键上。 */
void Window::hit_mouse(HWND canvas, POINT point) {
    const auto kind = diagram_kind(*this);
    if ((busy && !checking_profile) || kind == DiagramKind::none) return;
    RECT area{};
    GetClientRect(canvas, &area);
    RECT bounds{};
    if (kind == DiagramKind::g304) {
        bounds = fit_bounds(area, {124, 6, 276, 178}, 58, 100);
    } else {
        BITMAP bitmap{};
        if (!GetObjectW(mouse_photo(), sizeof(bitmap), &bitmap)) return;
        bounds = photo_bounds(area, kind, mouse_view, bitmap);
    }
    long best = scale(12) * scale(12);
    std::optional<unsigned> nearest;
    for (const auto& item : callouts(kind, mouse_view)) {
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
 * 先在画布上混合实物图或超采样示意图，再用归一化坐标绘制引线和热点。
 * 标签是独立的原生按钮，画布根据实际图像尺寸计算热点，使缩放与切换视角后仍能点选。
 */
void Window::paint_mouse(HWND canvas, HDC dc) {
    const auto kind = diagram_kind(*this);
    if (kind == DiagramKind::none) return;
    RECT rect{};
    GetClientRect(canvas, &rect);
    fill(dc, rect, color.panel);
    relief(dc, rect, scale(8), color.plot, color.divider, color, true);
    RECT bounds{};
    if (kind == DiagramKind::g304) {
        bounds = fit_bounds(rect, {124, 6, 276, 178}, 58, 100);
        paint_g304_schematic(dc, bounds, color, slot, std::max(1, scale(1)));
    } else {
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
        bounds = photo_bounds(rect, kind, mouse_view, bitmap);
        auto source = CreateCompatibleDC(dc);
        if (!source) return;
        const auto old_photo = SelectObject(source, photo);
        AlphaBlend(dc, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                   source, 0, 0, bitmap.bmWidth, bitmap.bmHeight, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
        SelectObject(source, old_photo);
        DeleteDC(source);
    }

    auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    for (const auto& item : callouts(kind, mouse_view)) {
        const auto p = photo_point(item.point, bounds);
        const auto accent = slot == item.slot ? color.accent : color.border;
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
