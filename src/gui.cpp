#include "gui.hpp"
#include "gui_strings.hpp"
#include <algorithm>
#include <bit>
#include <commctrl.h>
#include <cstdlib>
#include <ctime>
#include <dbt.h>
#include <dlgs.h>
#include <dwmapi.h>
#include <hidsdi.h>
#include <imm.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <utility>
#include <vssym32.h>
#include <windowsx.h>

namespace lgh::gui {
namespace {
constexpr ULONGLONG battery_cache_ms = 60000;
struct Handle {
    HANDLE value;
    ~Handle() { if (value) CloseHandle(value); }
};

template<class Function> Function dpi_api(const char* name) {
    return std::bit_cast<Function>(GetProcAddress(GetModuleHandleW(L"user32.dll"), name));
}

UINT system_dpi() {
    static const auto get_dpi = dpi_api<UINT(WINAPI*)()>("GetDpiForSystem");
    if (get_dpi) return get_dpi();
    auto dc = GetDC(nullptr);
    if (!dc) return 96;
    const auto value = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return value > 0 ? static_cast<UINT>(value) : 96;
}

UINT menu_target_dpi(HWND hwnd, std::optional<POINT> anchor) {
    if (anchor) {
        using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        static const auto get_monitor_dpi = []() -> GetDpiForMonitorFn {
            const auto shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return shcore ? std::bit_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor")) : nullptr;
        }();
        if (get_monitor_dpi) {
            UINT dpi_x = 0, dpi_y = 0;
            const auto monitor = MonitorFromPoint(*anchor, MONITOR_DEFAULTTONEAREST);
            if (monitor && SUCCEEDED(get_monitor_dpi(monitor, 0, &dpi_x, &dpi_y)) && dpi_x) return dpi_x;
        }
    }
    static const auto get_window_dpi = dpi_api<UINT(WINAPI*)(HWND)>("GetDpiForWindow");
    if (hwnd && get_window_dpi) {
        if (const auto value = get_window_dpi(hwnd)) return value;
    }
    const auto value = system_dpi();
    return value ? value : 96;
}

int system_metric_for_dpi(int metric, UINT dpi) {
    static const auto metrics = dpi_api<int(WINAPI*)(int, UINT)>("GetSystemMetricsForDpi");
    return metrics ? metrics(metric, dpi) : GetSystemMetrics(metric);
}

NONCLIENTMETRICSW menu_metrics_for_dpi(UINT dpi) {
    static const auto spi_dpi = dpi_api<BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT)>("SystemParametersInfoForDpi");
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (!spi_dpi || !spi_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi))
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    return ncm;
}

HTHEME open_menu_theme(HWND hwnd, UINT dpi) {
    HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON))
        return nullptr;
    using OpenThemeDataForDpiFn = HTHEME(WINAPI*)(HWND, LPCWSTR, UINT);
    static const auto open_dpi = std::bit_cast<OpenThemeDataForDpiFn>(
        GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), "OpenThemeDataForDpi"));
    if (open_dpi) {
        if (const auto theme = open_dpi(hwnd, L"Menu", dpi)) return theme;
    }
    return OpenThemeData(hwnd, L"Menu");
}

/**
 * Windows 11 仅对非自绘弹出菜单自动启用 DWMWCP_ROUNDSMALL；自绘菜单会回退到旧式
 * 仅在右侧和底部偏移的 SysShadow 窗口，同时 user32 会在非客户区绘制深灰外框 (#A0A0A0)
 * 与灰色内边 (#F0F0F0)。非高对比度下统一改成纯白表面、浅灰圆角边框与独立悬停底色。
 */
constexpr COLORREF tray_menu_border_color = RGB(230, 230, 230);

bool apply_tray_menu_dwm(HWND hwnd, bool light_surface) {
    const DWORD corner = DWMWCP_ROUNDSMALL;
    const bool round_ok = SUCCEEDED(DwmSetWindowAttribute(
        hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner)));
    if (!light_surface || !round_ok) return false;
    return SUCCEEDED(DwmSetWindowAttribute(
        hwnd, DWMWA_BORDER_COLOR, &tray_menu_border_color, sizeof(tray_menu_border_color)));
}

void paint_tray_menu_nc(HWND hwnd, HDC dc, bool has_dwm_border) {
    RECT window_rect{}, client_rect{};
    if (!GetWindowRect(hwnd, &window_rect) || !GetClientRect(hwnd, &client_rect)) return;
    POINT origin{client_rect.left, client_rect.top};
    ClientToScreen(hwnd, &origin);
    OffsetRect(&client_rect, origin.x - window_rect.left, origin.y - window_rect.top);
    OffsetRect(&window_rect, -window_rect.left, -window_rect.top);

    const int saved = SaveDC(dc);
    ExcludeClipRect(dc, client_rect.left, client_rect.top, client_rect.right, client_rect.bottom);
    if (!has_dwm_border) {
        // 不支持 DWMWA_BORDER_COLOR 的系统保留 1 像素浅灰外框，避免纯白菜单与浅色窗口边缘融在一起。
        if (const auto frame = CreateSolidBrush(tray_menu_border_color)) {
            FrameRect(dc, &window_rect, frame);
            DeleteObject(frame);
        }
        InflateRect(&window_rect, -1, -1);
    }
    FillRect(dc, &window_rect, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    if (saved) RestoreDC(dc, saved);
}

LRESULT CALLBACK tray_menu_subclass_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR uid, DWORD_PTR data) {
    const bool has_dwm_border = data != 0;
    if (message == WM_CREATE) {
        const LRESULT result = DefSubclassProc(hwnd, message, w, l);
        const bool dwm_border = apply_tray_menu_dwm(hwnd, true);
        SetWindowSubclass(hwnd, tray_menu_subclass_proc, uid, dwm_border ? 1 : 0);
        return result;
    }
    if (message == WM_ERASEBKGND) {
        RECT client{};
        GetClientRect(hwnd, &client);
        FillRect(reinterpret_cast<HDC>(w), &client, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        return 1;
    }
    if (message == WM_NCPAINT) {
        if (const auto dc = GetWindowDC(hwnd)) {
            paint_tray_menu_nc(hwnd, dc, has_dwm_border);
            ReleaseDC(hwnd, dc);
        }
        return 0;
    }
    if (message == WM_PRINT && (l & PRF_NONCLIENT)) {
        const LRESULT result = DefSubclassProc(hwnd, message, w, l & ~static_cast<LPARAM>(PRF_NONCLIENT));
        paint_tray_menu_nc(hwnd, reinterpret_cast<HDC>(w), has_dwm_border);
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, tray_menu_subclass_proc, uid);
    return DefSubclassProc(hwnd, message, w, l);
}

bool point_in_popup_menu(POINT pt) {
    struct Probe { POINT pt; bool inside = false; } probe{pt};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND menu, LPARAM param) -> BOOL {
        wchar_t name[16]{};
        if (!IsWindowVisible(menu) || !GetClassNameW(menu, name, static_cast<int>(std::size(name))) ||
            std::wcscmp(name, L"#32768") != 0)
            return TRUE;
        RECT rc{};
        auto& state = *reinterpret_cast<Probe*>(param);
        if (GetWindowRect(menu, &rc) && PtInRect(&rc, state.pt)) {
            state.inside = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&probe));
    return probe.inside;
}

POINT tray_click_point(POINT point, UINT ref_dpi) {
    POINT cursor{};
    const int snap = std::max(32, MulDiv(24, static_cast<int>(ref_dpi ? ref_dpi : 96), 96));
    if (GetCursorPos(&cursor) &&
        ((point.x == -1 && point.y == -1) ||
         (std::abs(cursor.x - point.x) <= snap && std::abs(cursor.y - point.y) <= snap)))
        return cursor;
    return point;
}

struct TrayMenuHook {
    HHOOK hook = nullptr;
    HHOOK msg_hook = nullptr;
    static inline thread_local HHOOK current = nullptr;
    static inline thread_local HHOOK current_msg = nullptr;
    static inline thread_local bool light_surface = false;
    static inline thread_local Window* owner = nullptr;

    static LRESULT CALLBACK proc(int code, WPARAM w, LPARAM l) {
        if (code == HC_ACTION) {
            const auto* msg = reinterpret_cast<const CWPSTRUCT*>(l);
            if (msg->message == WM_CREATE) {
                wchar_t name[32]{};
                if (GetClassNameW(msg->hwnd, name, static_cast<int>(std::size(name))) &&
                    std::wcscmp(name, L"#32768") == 0) {
                    const bool dwm_border = apply_tray_menu_dwm(msg->hwnd, light_surface);
                    if (light_surface) SetWindowSubclass(msg->hwnd, tray_menu_subclass_proc, 1, dwm_border ? 1 : 0);
                }
            }
        }
        return CallNextHookEx(current, code, w, l);
    }

    static LRESULT CALLBACK msg_proc(int code, WPARAM w, LPARAM l) {
        if (code == MSGF_MENU && owner && owner->handle_tray_menu_message(*reinterpret_cast<const MSG*>(l)))
            return 1;
        return CallNextHookEx(current_msg, code, w, l);
    }

    TrayMenuHook(bool custom_light, Window* menu_owner = nullptr) {
        light_surface = custom_light;
        owner = menu_owner;
        hook = current = SetWindowsHookExW(WH_CALLWNDPROC, proc, nullptr, GetCurrentThreadId());
        if (owner) msg_hook = current_msg = SetWindowsHookExW(WH_MSGFILTER, msg_proc, nullptr, GetCurrentThreadId());
    }
    ~TrayMenuHook() {
        if (msg_hook) UnhookWindowsHookEx(msg_hook);
        if (hook) UnhookWindowsHookEx(hook);
        current_msg = nullptr;
        current = nullptr;
        owner = nullptr;
        light_surface = false;
    }
};

/** 把目标客户区转换为窗口外框尺寸，早期 Windows 10 回退到系统 DPI 的 Win32 API。 */
void adjust_window_rect(RECT& rect, UINT dpi) {
    static const auto adjust = dpi_api<BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT)>("AdjustWindowRectExForDpi");
    if (!adjust || !adjust(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi))
        AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0);
}

/** Win32 在创建过程中即发出消息，先绑定窗口对象，再把消息交给它处理。 */
LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(l);
        auto* window = static_cast<Window*>(create->lpCreateParams);
        window->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return window ? window->dispatch(message, w, l) : DefWindowProcW(hwnd, message, w, l);
}

/** 只在文件选择期间初始化 Shell COM。取消返回空路径，所选条目必须有本地文件系统路径。 */
std::filesystem::path select_path(UiLocale tr, HWND owner, bool folder, const std::filesystem::path& initial) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    require(SUCCEEDED(com), "Cannot initialize Windows file picker", Errc::io);
    struct Com { ~Com() { CoUninitialize(); } } uninitialize;
    IFileOpenDialog* dialog = nullptr;
    require(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&dialog))), "Cannot open Windows file picker", Errc::io);
    const auto release_dialog = std::unique_ptr<IFileOpenDialog, void(*)(IFileOpenDialog*)>(dialog, [](auto* p) { p->Release(); });
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST;
    if (folder) options |= FOS_PICKFOLDERS;
    dialog->SetOptions(options);
    dialog->SetTitle(folder ? tr(ui::folderPicker) : tr(ui::backupPicker));
    const COMDLG_FILTERSPEC filters[]{{tr(ui::backupFilter), L"*.lghsnap;*.lghbackup"}};
    if (!folder) dialog->SetFileTypes(1, filters);
    if (!initial.empty()) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
            dialog->SetFolder(item);
            item->Release();
        }
    }
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    require(SUCCEEDED(shown), "File picker failed", Errc::io);
    IShellItem* result = nullptr;
    require(SUCCEEDED(dialog->GetResult(&result)), "Cannot get selected item", Errc::io);
    const auto release_item = std::unique_ptr<IShellItem, void(*)(IShellItem*)>(result, [](auto* p) { p->Release(); });
    PWSTR path = nullptr;
    require(SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &path)), "Cannot get selected path", Errc::io);
    const auto release_path = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>(path, &CoTaskMemFree);
    return std::filesystem::path(path);
}

/** 同一鼠标的两种连接各自有 HID 端点。优先恢复原连接，只有身份吻合才切换端点。 */
std::optional<std::size_t> find_device(const std::vector<ConnectedDevice>& devices, const ConnectedDevice& prior) {
    std::optional<std::size_t> alternative;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const auto& candidate = devices[i];
        if (!same_device(prior.snapshot.identity, candidate.snapshot.identity)) continue;
        if (prior.snapshot.connection == candidate.snapshot.connection) return i;
        if (!alternative) alternative = i;
    }
    return alternative;
}

bool active_profile_changed(const Snapshot& previous, const Snapshot& current) {
    return current.mode == 1 && (previous.mode != 1 || previous.active_sector != current.active_sector);
}

UiMessage failure_text(const Failure& failure) {
    if (failure.message.find(L"G HUB") != std::wstring::npos || failure.message.find(L"Conflicting application") != std::wstring::npos)
        return ui::closeLogitech;
    if (failure.message.find(L"Device changed") != std::wstring::npos)
        return ui::externalChange;
    if (failure.code == Errc::disconnected || failure.code == Errc::timeout)
        return ui::mouseTimeout;
    return failure.message;
}

/** 模态窗口沿用主面板及按钮配色，用窗口边框与下层内容分隔。 */
struct DialogAppearance {
    Window::Palette palette;
    HBRUSH background;

    explicit DialogAppearance(const Window::Palette& source) : palette(source) {
        palette.bg = palette.panel;
        background = CreateSolidBrush(palette.bg);
    }
    ~DialogAppearance() { DeleteObject(background); }

    void apply(HWND dialog) const {
        const BOOL dark = !palette.high_contrast;
        DwmSetWindowAttribute(dialog, 20, &dark, sizeof(dark));
        if (!dark) return;
        DwmSetWindowAttribute(dialog, DWMWA_CAPTION_COLOR, &palette.panel, sizeof(palette.panel));
        DwmSetWindowAttribute(dialog, DWMWA_BORDER_COLOR, &palette.border, sizeof(palette.border));
    }
};

struct CloseChoice {
    Window& app;
    DialogAppearance appearance;
    bool remember = false;
};

/** 关闭窗口沿用主界面的主题和按钮绘制。只有确认退出或隐藏时才读取复选框。 */
INT_PTR CALLBACK close_choice_proc(HWND dialog, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, l);
        auto& choice = *reinterpret_cast<CloseChoice*>(l);
        choice.appearance.apply(dialog);
        const auto tr = choice.app.tr;
        SetWindowTextW(dialog, tr(ui::closeTitle));
        SetDlgItemTextW(dialog, 301, tr(ui::closeQuestion));
        SetDlgItemTextW(dialog, IDYES, tr(ui::exitApp));
        SetDlgItemTextW(dialog, IDNO, tr(ui::hideToTray));
        SetDlgItemTextW(dialog, chx1, tr(ui::rememberClose));
        SendDlgItemMessageW(dialog, 301, WM_SETFONT, reinterpret_cast<WPARAM>(choice.app.heading_font), FALSE);
        for (auto id : {IDYES, IDNO}) choice.app.style_button(GetDlgItem(dialog, id));
        choice.app.style_checkbox(GetDlgItem(dialog, chx1), choice.appearance.palette);
        if (!choice.app.show_combo_focus)
            SendMessageW(dialog, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS | UISF_HIDEACCEL), 0);
        return TRUE;
    }
    auto* choice = reinterpret_cast<CloseChoice*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!choice) return FALSE;
    if (message == WM_CTLCOLORDLG) return reinterpret_cast<INT_PTR>(choice->appearance.background);
    if (message == WM_CTLCOLORSTATIC) {
        const auto dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, choice->appearance.palette.bg);
        SetTextColor(dc, choice->appearance.palette.text);
        return reinterpret_cast<INT_PTR>(choice->appearance.background);
    }
    if (message == WM_DRAWITEM) {
        choice->app.draw_item(*reinterpret_cast<const DRAWITEMSTRUCT*>(l), choice->appearance.palette);
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(w) == chx1 && HIWORD(w) == BN_CLICKED) {
        InvalidateRect(GetDlgItem(dialog, chx1), nullptr, FALSE);
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(w) == IDYES || LOWORD(w) == IDNO)) {
        choice->remember = IsDlgButtonChecked(dialog, chx1) == BST_CHECKED;
        EndDialog(dialog, LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
constexpr int confirm_heading = 301, confirm_body = 302;
struct Confirmation {
    Window& app;
    DialogAppearance appearance;
    std::wstring heading, text;
    const std::vector<std::pair<int, const wchar_t*>>& choices;
    int default_id;
    int primary_id = IDYES;
    int danger_id = 0;
};

/** 只替换外观，保留对话框管理器对原生按钮、默认动作和键盘焦点的处理。 */
LRESULT CALLBACK confirm_button_proc(HWND child, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT || message == WM_PRINTCLIENT) {
        const auto& confirmation = *reinterpret_cast<const Confirmation*>(context);
        PAINTSTRUCT paint{};
        const auto dc = message == WM_PAINT ? BeginPaint(child, &paint) : reinterpret_cast<HDC>(w);
        const auto state = SendMessageW(child, BM_GETSTATE, 0, 0);
        DRAWITEMSTRUCT item{};
        item.CtlType = ODT_BUTTON;
        item.CtlID = static_cast<UINT>(GetDlgCtrlID(child));
        if (state & BST_PUSHED) item.itemState |= ODS_SELECTED;
        if (GetFocus() == child) {
            item.itemState |= ODS_FOCUS;
            if (SendMessageW(child, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)
                item.itemState |= ODS_NOFOCUSRECT;
        }
        item.hwndItem = child;
        item.hDC = dc;
        GetClientRect(child, &item.rcItem);
        const int id = static_cast<int>(item.CtlID);
        const auto role = id == confirmation.primary_id ? ButtonRole::primary :
            id == confirmation.danger_id ? ButtonRole::danger : ButtonRole::normal;
        confirmation.app.draw_item(item, confirmation.appearance.palette, role);
        if (message == WM_PAINT) EndPaint(child, &paint);
        return 0;
    }
    const auto result = DefSubclassProc(child, message, w, l);
    if (message == BM_SETSTATE || message == BM_SETSTYLE || message == WM_SETFOCUS ||
        message == WM_KILLFOCUS || message == WM_UPDATEUISTATE)
        InvalidateRect(child, nullptr, FALSE);
    return result;
}

/** 根据说明的实际折行高度摆放按钮。新增、删除和恢复沿用各自的确认文字与安全默认选项。 */
INT_PTR CALLBACK confirm_proc(HWND dialog, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto& confirmation = *reinterpret_cast<Confirmation*>(l);
        auto& app = confirmation.app;
        SetWindowLongPtrW(dialog, DWLP_USER, l);
        confirmation.appearance.apply(dialog);
        const auto heading = GetDlgItem(dialog, confirm_heading);
        const auto body = GetDlgItem(dialog, confirm_body);
        SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(app.heading_font), FALSE);
        SendMessageW(body, WM_SETFONT, reinterpret_cast<WPARAM>(app.normal_font), FALSE);
        SetWindowTextW(heading, confirmation.heading.c_str());
        SetWindowTextW(body, confirmation.text.c_str());

        RECT client{}, outer{};
        GetClientRect(dialog, &client);
        GetWindowRect(dialog, &outer);
        const int margin = app.scale(20), button_height = app.scale(Window::control_height);
        const int heading_y = app.scale(16), body_y = app.scale(54);
        RECT measure{0, 0, client.right - 2 * margin, 0};
        const auto dc = GetDC(body);
        const auto font = SelectObject(dc, app.normal_font);
        DrawTextW(dc, confirmation.text.c_str(), -1, &measure, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
        SelectObject(dc, font);
        ReleaseDC(body, dc);
        const int buttons_y = body_y + measure.bottom + app.scale(24);
        const int client_height = buttons_y + button_height + margin;
        SetWindowPos(dialog, nullptr, outer.left, outer.top + (client.bottom - client_height) / 2,
                     outer.right - outer.left, outer.bottom - outer.top + client_height - client.bottom,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        MoveWindow(heading, margin, heading_y, client.right - 2 * margin, app.scale(28), FALSE);
        MoveWindow(body, margin, body_y, client.right - 2 * margin, measure.bottom + app.scale(2), FALSE);

        for (auto id : {IDYES, IDNO, IDCANCEL}) ShowWindow(GetDlgItem(dialog, id), SW_HIDE);
        const int button_width = std::min(app.scale(128), (static_cast<int>(client.right) - 2 * margin - app.scale(16)) / 3);
        int x = client.right - margin - static_cast<int>(confirmation.choices.size()) * (button_width + app.scale(8)) + app.scale(8);
        for (const auto& [id, text] : confirmation.choices) {
            const auto child = GetDlgItem(dialog, id);
            SetWindowTextW(child, text);
            app.style_button(child);
            SetWindowSubclass(child, confirm_button_proc, 1, reinterpret_cast<DWORD_PTR>(&confirmation));
            MoveWindow(child, x, buttons_y, button_width, button_height, FALSE);
            ShowWindow(child, SW_SHOWNA);
            x += button_width + app.scale(8);
        }
        if (!app.show_combo_focus)
            SendMessageW(dialog, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS | UISF_HIDEACCEL), 0);
        SendMessageW(dialog, DM_SETDEFID, static_cast<WPARAM>(confirmation.default_id), 0);
        SetFocus(GetDlgItem(dialog, confirmation.default_id));
        return FALSE;
    }
    const auto* confirmation = reinterpret_cast<const Confirmation*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!confirmation) return FALSE;
    const auto& appearance = confirmation->appearance;
    if (message == WM_CTLCOLORDLG) return reinterpret_cast<INT_PTR>(appearance.background);
    if (message == WM_CTLCOLORSTATIC) {
        const auto dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, appearance.palette.bg);
        SetTextColor(dc, GetDlgCtrlID(reinterpret_cast<HWND>(l)) == confirm_heading ?
                     appearance.palette.text : appearance.palette.secondary);
        return reinterpret_cast<INT_PTR>(appearance.background);
    }
    if (message == WM_CLOSE) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        const int id = LOWORD(w);
        if (id == IDCANCEL || std::any_of(confirmation->choices.begin(), confirmation->choices.end(),
                                       [id](const auto& item) { return item.first == id; })) {
            EndDialog(dialog, id);
            return TRUE;
        }
    }
    return FALSE;
}

}

void Window::release_photos() {
    for (auto& photo : photos) {
        if (photo) DeleteObject(photo);
        photo = nullptr;
    }
    photo_kind = DiagramKind::none;
}

Window::~Window() {
    if (worker.joinable()) worker.join();
    clear_tray_menu();
    for (auto font : {normal_font, small_font, title_font, heading_font, strong_font}) if (font) DeleteObject(font);
    for (auto brush : {bg_brush, panel_brush, dpi_panel_brush, field_brush}) if (brush) DeleteObject(brush);
    release_photos();
}

bool Window::dirty() const {
    return draft && (draft->dirty() || std::find(dpi_valid.begin(), dpi_valid.end(), false) != dpi_valid.end());
}

/** 只有完成读取且连接未变化的结果，才能用于判断草稿是否仍可保存。 */
bool Window::matches_latest() const {
    return fresh && base && selected && same_save_baseline(base->snapshot, devices.at(*selected).snapshot);
}

/** 检查当前鼠标和固件是否受本机验证记录覆盖。仅恢复入口允许指定目标 CRC 损坏。 */
bool Window::evidence_matches() const {
    if (!evidence || !base) return false;
    try { evidence->validate_for(base->snapshot, damaged); return true; }
    catch (const std::exception&) { return false; }
}

/** 这些门槛控制界面能否发起写入，事务仍会在设备上重新执行一致性及冲突检查。 */
std::wstring Window::access_issue() const {
    if (!base) return L"";
    if (!matches_latest()) return tr(ui::baselineStale);
    if (!backend.writes_enabled()) return tr(ui::readOnly);
    if (conflicting) return tr(ui::toolsRunning);
    if (!evidence) return evidence_note.empty()
        ? tr(ui::needEvidence)
        : tr(ui::reselectEvidence);
    if (!evidence_matches())
        return tr(ui::wrongEvidence);
    return {};
}

/** 检查尚未写入草稿的文本错误和运行档位引用，再用正式编码器验证完整补丁。 */
std::wstring Window::validation_issue() const {
    if (!draft || !base) return {};
    for (std::size_t i = 0; i < dpi_valid.size(); ++i)
        if (!dpi_valid[i]) return tr(ui::stage) + std::to_wstring(i + 1) + tr(ui::unsupportedStageDpi);
    if (draft->active_dpi && !draft->dpi.values.at(*draft->active_dpi)) return tr(ui::enableTargetStage);
    const auto& snapshot = base->snapshot;
    if (snapshot.mode == 1 && snapshot.active_sector == sector && snapshot.dpi_index < 5 &&
        draft->original.dpi.values[snapshot.dpi_index] && !draft->dpi.values[snapshot.dpi_index] && !draft->active_dpi)
        return tr(ui::activeStageDisabled);
    try {
        (void)apply_patch(base->snapshot, draft->patch(sector));
    } catch (const Error& e) {
        if (std::string_view(e.what()).find("left button") != std::string_view::npos) return tr(ui::leftClickRequired);
        if (std::string_view(e.what()).find("Default/Shift") != std::string_view::npos) return tr(ui::stageReferences);
        return widen(e.what());
    }
    return {};
}

void Window::status_text(UiMessage text, Tone style) {
    status = std::move(text);
    tone = style;
    render_status();
}

/**
 * 同一窗口只运行一个操作，避免扫描、写入或恢复交错。
 * 工作线程只使用请求副本并拥有操作所需的设备句柄。完成消息到达后，UI 先 join，
 * 再读取结果，确保设备会话已经结束，也为结果的跨线程访问建立同步。
 */
void Window::start(std::function<Outcome()> job, bool write) {
    if (busy) return;
    busy = true;
    writing = write;
    job_epoch = connection_epoch;
    try {
        worker = std::thread([this, job = std::move(job)] {
            try { outcome = job(); }
            catch (const Error& e) { outcome = Failure{widen(e.what()), e.code}; }
            catch (const std::exception& e) { outcome = Failure{widen(e.what()), {}}; }
            PostMessageW(hwnd, work_done, 0, 0);
        });
    } catch (const std::exception& e) {
        busy = writing = close_after_save = false;
        status_text(ui::startFailed + widen(e.what()), Tone::warning);
    }
    if (!checking_profile) render();
}

/** 显式读取时重新枚举端点。正在运行的事务结束后再处理恢复窗口发出的读取请求。 */
void Window::read() {
    if (modal) return;
    if (busy && !preview_job) { refresh_pending = true; return; }
    if (stop_preview([this] { read(); })) return;
    preview_blocked = false;
    fresh = false;
    status_text(ui::scanning);
    start([this, path = evidence_path] {
        ReadOutcome result{backend.scan(), {}, {}};
        if (!path.empty()) {
            try { result.evidence = backend.load_evidence(path); }
            catch (const std::exception& e) { result.evidence_note = ui::evidenceReadFailed + widen(e.what()); }
        }
        return result;
    });
}

void Window::check_profile(bool include_battery) {
    if (busy || modal || !fresh || !selected || devices.at(*selected).snapshot.caps.descriptor.empty()) return;
    checking_profile = true;
    checking_battery = include_battery;
    start([this, index = *selected, device = devices.at(*selected), include_battery] {
        ProfileRead result{index, {}, include_battery};
        result.snapshot = backend.read_profile_change(device, include_battery ? &result.battery : nullptr);
        return result;
    });
    if (!busy) checking_profile = checking_battery = false;
}

bool Window::can_edit_dpi() const {
    return (!busy || preview_job || checking_profile) && !after_preview && draft && matches_latest() && backend.writes_enabled() &&
           !base->snapshot.caps.dpi_values.empty();
}

std::optional<unsigned> Window::applied_dpi_slot() const {
    if (!fresh || !base || !draft || !selected) return {};
    if (live_preview && !unverified_preview && live_preview->slot) return *live_preview->slot;
    const auto& live = devices.at(*selected).snapshot;
    if (!unverified_preview && live.mode == 1 && live.active_sector == sector && live.dpi_index < dpi_text.size())
        return live.dpi_index;
    return {};
}

/**
 * 选中标尺档位即设置保存的运行目标。拖动更新同一档位，HID 忙时仅保留最新位置，
 * 避免快速拖动把旧位置堆积到松手之后。草稿与设备确认过的运行值分别显示。
 */
void Window::select_dpi(unsigned index, std::uint16_t value, bool update_text) {
    if (!can_edit_dpi() || index >= dpi_text.size() || !draft->dpi.values[index] ||
        !supports_dpi(base->snapshot.caps, value)) return;
    const auto& snapshot = base->snapshot;
    marker = index;
    draft->dpi.values[index] = value;
    if (update_text) dpi_text[index] = std::to_wstring(value);
    dpi_valid[index] = true;
    const auto slot = static_cast<std::uint8_t>(index);
    draft->active_dpi = snapshot.mode == 1 && snapshot.active_sector == sector && snapshot.dpi_index == slot
        ? std::nullopt : std::optional(slot);
    if (!preview_blocked && access_issue().empty() && (snapshot.mode != 1 || snapshot.active_sector) &&
        supports_dpi(snapshot.caps, snapshot.current_dpi)) {
        const DpiPreview target{value, slot};
        if (preview_job || checking_profile) queued_preview = target;
        else if (live_preview ? live_preview->value != value || live_preview->slot != slot :
                                value != snapshot.current_dpi || snapshot.dpi_index != slot || snapshot.active_sector != sector)
            run_preview(target);
    }
    render();
}

void Window::run_preview(DpiPreview target) {
    // 轮询期间只缓存最后一次输入，等会话结束再确认，避免弹窗处理消息时切换设备。
    // 取消后保留本地草稿，直到重新读取才允许再次试用，避免每个输入事件都触发确认。
    if (target.slot && !confirm_unlisted_write()) {
        preview_blocked = true;
        render();
        return;
    }
    // 恢复断线时仍保留已确认的传感器值，用于识别外部调档。只有预览本身丢回复才没有可信的预期值。
    std::optional<std::uint16_t> expected;
    if (live_preview) expected = live_preview->value;
    else if (!unverified_preview) expected = base->snapshot.current_dpi;
    preview_job = target;
    start([this, device = *base, expected, target] {
        return DpiReadback{backend.preview_dpi(device, expected, target.value, !target.slot)};
    });
    if (!busy) {
        preview_job.reset();
        after_preview = {};
        render();
    }
}

bool Window::stop_preview(std::function<void()> next) {
    if (after_preview) return true;
    queued_preview.reset();
    // 定时核对与 DPI 恢复共用一个设备会话，先接收核对结果再决定是否仍需恢复旧 DPI。
    if (checking_profile) {
        after_preview = std::move(next);
        render();
        return true;
    }
    if (!preview_job && !unverified_preview && (!live_preview || live_preview->value == base->snapshot.current_dpi)) {
        live_preview.reset();
        return false;
    }
    if (dpi_track && GetCapture() == dpi_track) ReleaseCapture();
    after_preview = std::move(next);
    if (!preview_job) run_preview({base->snapshot.current_dpi, {}});
    else render();
    return true;
}

/**
 * 读取结果按设备身份匹配原草稿。板载字节和运行选择都一致时可更新连接端点，
 * 否则继续显示原草稿并阻止写入。保存仅用事务已经验证的快照建立新基准，
 * 不确定结果保留草稿并要求重新读取。
 */
void Window::accept_result() {
    if (!worker.joinable()) return;
    worker.join();
    const bool was_write = writing;
    const bool was_checking_profile = std::exchange(checking_profile, false);
    const bool was_checking_battery = std::exchange(checking_battery, false);
    busy = writing = false;
    const bool connection_stable = job_epoch == connection_epoch;
    if (auto target = std::exchange(preview_job, {})) {
        auto next = std::exchange(after_preview, {});
        if (const auto* failure = std::get_if<Failure>(&outcome)) {
            preview_blocked = true;
            queued_preview.reset();
            if (!target->slot) unverified_preview = true;
            else if (failure->code != Errc::conflict && failure->code != Errc::unsupported) {
                live_preview.reset();
                unverified_preview = true;
            }
            if (!target->slot || !connection_stable || failure->code != Errc::unsupported) fresh = false;
            status_text((target->slot ? ui::previewFailed : ui::previewRestoreFailed) + failure_text(*failure), Tone::warning);
            // 恢复失败时保留基准和恢复责任，下一次重新读取或放弃草稿会再次尝试。
            if (!target->slot) {
                // 排队的刷新和退出也会调用 stop_preview，不能由它们再次发起恢复。
                refresh_pending = close_pending = false;
                pending_tray_menu.reset();
                pending_tray_from_left = false;
                next = {};
            }
        } else {
            const auto actual = std::get<DpiReadback>(outcome).value;
            if (target->slot && actual) {
                live_preview = DpiPreview{*actual, target->slot};
                unverified_preview = false;
                if (*actual != target->value) {
                    status_text(ui::previewRequested + std::to_wstring(target->value) + ui::previewReadback +
                                std::to_wstring(*actual) + ui::dpiPeriod, Tone::preview_mismatch);
                } else if (tone == Tone::preview_mismatch) status_text(L"");
            } else {
                live_preview.reset();
                unverified_preview = preview_blocked = false;
                if (!actual || !connection_stable) fresh = false;
                if (!actual) {
                    preview_changed_externally = true;
                    status_text(ui::externalChange, Tone::warning);
                } else if (tone == Tone::preview_mismatch) status_text(L"");
            }
        }
        outcome = std::monostate{};
        if (next) {
            if (!stop_preview(next)) { render(); next(); }
        } else if (auto pending = std::exchange(queued_preview, {});
                   pending && connection_stable && fresh && (pending->value != target->value || pending->slot != target->slot)) {
            run_preview(*pending);
        } else render();
        if (!busy && IsWindow(hwnd)) finish_pending(true, true);
        return;
    }
    const auto profile_target = std::exchange(profile_change_target, {});
    const bool was_importing = std::exchange(importing_evidence, false);
    bool saved = false;
    bool redraw = !was_checking_profile;
    if (auto* readback = std::get_if<ReadOutcome>(&outcome)) {
        if (connection_stable) next_battery_check = GetTickCount64() + battery_cache_ms;
        const auto prior = base;
        const auto prior_sector = sector;
        const bool keep = dirty();
        devices = std::move(readback->scan.devices);
        evidence = std::move(readback->evidence);
        evidence_note = std::move(readback->evidence_note);
        evidence_import_error.clear();
        conflicting = readback->scan.conflicting_tools;
        fresh = connection_stable;
        auto index = prior ? find_device(devices, *prior) : std::nullopt;
        // 放弃草稿会立即重读。仅为同一设备保留跳过恢复的原因，优先报告断连、损坏等读取问题。
        const bool kept_external = std::exchange(preview_changed_externally, false) && index;
        if (!keep && !index && !devices.empty()) index = 0;
        selected = index;
        const bool follow = prior && index && active_profile_changed(prior->snapshot, devices.at(*index).snapshot);
        if (!keep) adopt(index, follow ? 0 : prior_sector);
        else if (matches_latest()) base = devices.at(*selected);
        if (!connection_stable) status_text(ui::connectionChangedDuringRead, Tone::warning);
        else if (!index) status_text(readback->scan.note.empty() ? UiMessage(ui::draftDisconnected) : std::move(readback->scan.note), Tone::warning);
        else if (keep && !matches_latest()) status_text(ui::draftStale, Tone::warning);
        else if (damaged) status_text(ui::profile + std::to_wstring(*damaged) + ui::checksumFailed, Tone::warning);
        else if (!draft) status_text(ui::unreadableProfile, Tone::warning);
        else if (kept_external) status_text(ui::externalChangeKept, Tone::warning);
        else status_text(keep ? ui::draftVerified : ui::profileRead, keep ? Tone::ok : Tone::clean);
    } else if (auto* profile = std::get_if<ProfileRead>(&outcome)) {
        if (connection_stable && selected == profile->index && profile->battery_checked) {
            devices.at(*selected).battery = profile->battery;
            redraw = true;
        }
        if (connection_stable && selected == profile->index && profile->snapshot) {
            redraw = true;
            auto& live = devices.at(*selected).snapshot;
            const bool follow = active_profile_changed(live, *profile->snapshot);
            // 固件切换配置或 DPI 档位后，恢复旧预览值会覆盖鼠标刚选中的运行 DPI。
            if (live.mode != profile->snapshot->mode || follow || live.dpi_index != profile->snapshot->dpi_index) {
                live_preview.reset();
                unverified_preview = preview_blocked = false;
            }
            live = std::move(*profile->snapshot);
            const bool keep = dirty();
            if (!keep) adopt(selected, follow ? 0 : sector);
            else if (matches_latest()) base = devices.at(*selected);
            const bool stale_draft = keep && !matches_latest();
            status_text(stale_draft ? ui::runtimeChanged : ui::runtimeSynced,
                        stale_draft ? Tone::warning : Tone::ok);
        }
    } else if (auto* imported = std::get_if<ImportedEvidence>(&outcome)) {
        const bool unlisted = !mouse_model(imported->evidence.wired.identity);
        bool accept_import = true;
        if (was_importing && unlisted) {
            const auto name = widen(imported->evidence.wired.identity.name);
            const auto detail = tr(ui::openQuote) + (name.empty() ? tr(ui::unnamedMouse) : name) +
                tr(ui::confirmUnlistedImportBody);
            accept_import = ask(tr(ui::confirmUnlistedImport), detail, {{IDYES, tr(ui::load)}, {IDCANCEL, tr(ui::cancel)}}, IDCANCEL) == IDYES;
        }
        if (accept_import) {
            if (unlisted && !imported->remembered)
                imported->remembered = backend.remember_evidence(imported->path);
            evidence = std::move(imported->evidence);
            evidence_path = std::move(imported->path);
            evidence_note.clear();
            evidence_import_error.clear();
            status_text(imported->remembered ? ui::filesLoaded : ui::filesLoadedSession, Tone::ok);
        } else {
            evidence_import_error.clear();
            status_text(ui::importCancelled);
        }
    } else if (auto* runtime = std::get_if<RuntimeSelection>(&outcome)) {
        if (selected) {
            devices.at(*selected).snapshot = std::move(runtime->snapshot);
            if (dirty()) base = devices.at(*selected);
            // 切配置时跟随已核对的生效槽位，单独切 DPI 时保留当前编辑槽位。
            else adopt(selected, runtime->follow_active_profile ? 0 : sector);
        }
        fresh = connection_stable && selected.has_value();
        saved = fresh;
        status_text(fresh ? ui::runtimeVerified : ui::connectionChanged,
                    fresh ? Tone::ok : Tone::warning);
    } else if (auto* result = std::get_if<SaveResult>(&outcome)) {
        const auto backup = result->backup.empty() ? L"" : ui::backupSuffix + result->backup.filename().wstring();
        switch (result->state) {
        case SaveState::success:
        case SaveState::unchanged:
            if (result->verified_snapshot && selected) {
                devices.at(*selected).snapshot = std::move(*result->verified_snapshot);
                adopt(selected, profile_target.value_or(sector));
                saved = true;
            }
            fresh = connection_stable && saved;
            if (!saved) status_text(ui::reloadState, Tone::warning);
            else if (!fresh) status_text(ui::savedThenDisconnected + backup, Tone::warning);
            else status_text(profile_target ? ui::profilesUpdated + backup :
                             result->state == SaveState::success ? ui::saveVerified + backup :
                             ui::alreadySaved, Tone::ok);
            break;
        case SaveState::failed:
            fresh = false;
            status_text((result->inactive_profile_changed ? ui::unpublishedCopy :
                         profile_target ? ui::profilesUnchanged : ui::saveFailedVerified) + backup, Tone::warning);
            break;
        case SaveState::persisted_activation_failed:
            fresh = false;
            status_text(ui::activationUnverified + backup, Tone::warning);
            break;
        case SaveState::uncertain:
            fresh = false;
            status_text((profile_target ? ui::profilesUnverified :
                         ui::restoreUnverified) + backup, Tone::warning);
            break;
        }
    } else if (auto* failure = std::get_if<Failure>(&outcome)) {
        // 空闲轮询遇到休眠可在下次重试。已发现身份冲突或有操作在等候核对时，必须先让旧基准失效。
        const bool idle_check = was_checking_profile && !pending_tray_menu && !after_preview && !queued_preview;
        if (idle_check && (failure->code == Errc::timeout || failure->code == Errc::disconnected)) {
            if (was_checking_battery && selected) {
                redraw = devices.at(*selected).battery.has_value();
                devices.at(*selected).battery.reset();
            }
        } else {
            redraw = true;
            if (was_checking_profile || failure->code == Errc::disconnected || failure->code == Errc::conflict ||
                failure->code == Errc::timeout || failure->code == Errc::io ||
                (was_write && failure->code == Errc::protocol) || !connection_stable) fresh = false;
            if (was_importing) evidence_import_error = ui::importFailed + failure_text(*failure);
            status_text((was_write ? ui::writeFailed : ui::operationFailed) + failure_text(*failure), Tone::warning);
        }
    }
    const bool need_battery = was_checking_profile && !was_checking_battery && !std::holds_alternative<Failure>(outcome);
    outcome = std::monostate{};
    if (redraw) render();
    const bool exit_saved = std::exchange(close_after_save, false) && saved;
    if (exit_saved) { DestroyWindow(hwnd); return; }
    if (was_checking_profile) {
        if (auto next = std::exchange(after_preview, {})) {
            if (!stop_preview(next)) { render(); next(); }
            if (!IsWindow(hwnd) || busy) return;
        }
    }
    // 写入期间恢复窗口会排队一次读取。保留失败原因和备份位置，留待用户明确重读。
    if (was_write && !saved) refresh_pending = false;
    finish_pending(!was_write || saved, need_battery);
    if (was_checking_profile) {
        if (auto pending = std::exchange(queued_preview, {});
            pending && !busy && !hidden && (!hwnd || IsWindow(hwnd)) &&
            !preview_blocked && matches_latest() && access_issue().empty()) run_preview(*pending);
    }
}

void Window::finish_pending(bool allow_close, bool refresh_menu) {
    if (std::exchange(close_pending, false)) {
        // 写入失败时保留结果和草稿，下一次关闭由用户重新决定。
        if (allow_close) request_close();
        if (!IsWindow(hwnd) || busy) return;
    }
    if (auto point = std::exchange(pending_tray_menu, {})) {
        tray_menu(*point, refresh_menu);
        if (!IsWindow(hwnd) || busy) return;
    }
    if (std::exchange(refresh_pending, false) && !hidden) read();
}

/** 建立选定配置的编辑基准，并同步与原生 DPI 输入框关联的文本状态。 */
void Window::set_profile(std::uint16_t target) {
    sector = target;
    draft.reset();
    dpi_text.fill(L"");
    dpi_valid.fill(true);
    if (!base || !target || damaged) return;
    try {
        draft.emplace(profile_settings(base->snapshot, target));
        for (std::size_t i = 0; i < dpi_text.size(); ++i)
            if (draft->dpi.values[i]) dpi_text[i] = std::to_wstring(draft->dpi.values[i]);
        const auto& snapshot = base->snapshot;
        marker = snapshot.mode == 1 && snapshot.active_sector == target &&
            snapshot.dpi_index < dpi_text.size() && draft->dpi.values[snapshot.dpi_index] ?
            snapshot.dpi_index : draft->dpi.default_index;
    } catch (const std::exception&) {
        // 未识别的配置仍显示设备运行读数，写入入口保持禁用。
    }
}

/** 用户切换或丢弃草稿时才采用新基准。CRC 损坏时仅开放可安全恢复的目标配置。 */
void Window::adopt(std::optional<std::size_t> index, std::uint16_t preferred_sector) {
    if (selected != index) preview_blocked = false;
    selected = index;
    base.reset();
    damaged.reset();
    profiles.clear();
    if (index) {
        base = devices.at(*index);
        const auto& s = base->snapshot;
        try { validate_snapshot(s); profiles = enabled_profiles(s); }
        catch (const std::exception&) {
            damaged = recoverable_sector(s);
            if (damaged) profiles = {*damaged};
        }
        if (!profiles.empty()) {
            if (std::find(profiles.begin(), profiles.end(), preferred_sector) == profiles.end())
                preferred_sector = std::find(profiles.begin(), profiles.end(), s.active_sector) != profiles.end() ?
                                   s.active_sector : profiles.front();
        } else preferred_sector = 0;
    } else preferred_sector = 0;
    set_profile(preferred_sector);
}

std::optional<std::uint16_t> Window::unused_profile() const {
    if (!draft || !base) return {};
    const auto capacity = layout(base->snapshot).profiles;
    for (std::uint16_t candidate = 1; candidate <= capacity; ++candidate)
        if (std::find(profiles.begin(), profiles.end(), candidate) == profiles.end()) return candidate;
    return {};
}

/** 确认后立即提交目录变更。先结束预览，成功读回后才改用新配置并清除旧草稿。 */
void Window::change_profile(bool add) {
    if (checking_profile) {
        stop_preview([this, add, target = sector] { if (sector == target) change_profile(add); });
        return;
    }
    if (busy || !draft || !access_issue().empty()) return;
    const auto target = add ? unused_profile() : profiles.size() > 1 ? std::optional(sector) : std::nullopt;
    if (!target) return;
    const auto source = add ? std::optional(sector) : std::nullopt;
    const auto operation = add ? tr(ui::addProfile) : tr(ui::removeCurrent);
    auto prompt = add ? tr(ui::copyProfile) + std::to_wstring(sector) + tr(ui::copyTarget) +
                        std::to_wstring(*target) + tr(ui::period) :
                        tr(ui::removeFromList) + std::to_wstring(sector) + tr(ui::period);
    if (!add && base->snapshot.mode == 1 && base->snapshot.active_sector == sector) {
        const auto fallback = profiles.front() == sector ? profiles.at(1) : profiles.front();
        prompt += tr(ui::switchFirst) + std::to_wstring(fallback) + tr(ui::period);
    }
    if (dirty()) prompt += tr(ui::discardAfterChange);
    prompt += tr(ui::backUpFirst);
    if (ask(operation, prompt, {{IDYES, add ? tr(ui::addProfile) : tr(ui::removeProfile)}, {IDCANCEL, tr(ui::cancel)}},
            IDCANCEL, add ? IDYES : 0, add ? 0 : IDYES) != IDYES ||
        !confirm_unlisted_write() || !access_issue().empty()) return;
    auto commit = [this, target = *target, source] {
        if (!access_issue().empty()) return;
        profile_change_target = target;
        status_text(ui::updatingProfiles);
        start([this, device = *base, record = *evidence, target, source] {
            return backend.change_profile(device, record, target, source);
        }, true);
        if (!busy) profile_change_target.reset();
    };
    if (!stop_preview(commit)) commit();
}

/** 先在工作线程验证文件夹中的全部证据，通过后才替换当前路径与验证记录。 */
void Window::choose_evidence() {
    // 结束实时预览期间可能已返回编辑器，文件夹对话框仍归设置页。
    if (!showing_settings) return;
    if (stop_preview([this] { choose_evidence(); })) return;
    try {
        modal = true;
        const auto path = select_path(tr, hwnd, true, evidence_path);
        modal = false;
        if (path.empty()) return;
        evidence_import_error.clear();
        importing_evidence = true;
        status_text(ui::checkingEvidence);
        start([this, path] {
            auto record = backend.load_evidence(path);
            const bool known = mouse_model(record.wired.identity) != nullptr;
            // 未收录型号待用户确认载入后再写入注册表，避免取消导入时误记住新路径。
            return ImportedEvidence{std::move(record), path, known ? backend.remember_evidence(path) : false};
        });
        if (!busy) {
            importing_evidence = false;
            evidence_import_error = status;
            render();
        }
    } catch (const std::exception& e) {
        modal = false;
        status_text(ui::folderPickerFailed + widen(e.what()), Tone::warning);
        evidence_import_error = status;
        render();
    }
}

/** 每次运行按设备身份记录首次写入确认，取消后下次操作仍需确认。 */
bool Window::confirm_unlisted_write() {
    if (!base || mouse_model(base->snapshot.identity) != nullptr) return true;
    const auto& id = base->snapshot.identity;
    const auto key = std::pair{id.unit_id, id.model_id};
    if (std::find(confirmed_unlisted_writes.begin(), confirmed_unlisted_writes.end(), key) != confirmed_unlisted_writes.end())
        return true;
    const auto name = widen(id.name);
    const auto prompt = tr(ui::openQuote) + (name.empty() ? tr(ui::unnamedMouse) : name) +
        tr(ui::confirmUnlistedWriteBody);
    if (dpi_track && GetCapture() == dpi_track) ReleaseCapture();
    if (ask(tr(ui::confirmUnlistedWrite), prompt, {{IDYES, tr(ui::continueAction)}, {IDCANCEL, tr(ui::cancel)}}, IDCANCEL) != IDYES)
        return false;
    // 模态窗口仍会分发拔插消息，确认只适用于弹窗时选中的设备。
    if (!base || base->snapshot.identity.unit_id != key.first || base->snapshot.identity.model_id != key.second ||
        !access_issue().empty()) return false;
    confirmed_unlisted_writes.push_back(key);
    return true;
}

/**
 * 将草稿补丁和编辑前快照作为一个请求交给工作线程，服务据此检测外部写入。
 * 从主机模式切换时先取得用户确认，再检查模态期间有没有发生拔插或基准失效。
 * 退出时保存也走同一事务，只有已验证的成功结果才触发关闭。
 */
void Window::save(bool exit) {
    if (busy && !preview_job && !checking_profile) return;
    const auto issue = access_issue();
    const auto validation = validation_issue();
    if (!base || !draft || !dirty() || !issue.empty() || !validation.empty()) return;
    if (stop_preview([this, exit] { save(exit); })) return;
    if (!confirm_unlisted_write()) return;
    const bool switch_mode = base->snapshot.mode != 1;
    if (switch_mode && ask(tr(ui::useOnboard), tr(ui::saveSwitchMode),
                          {{IDYES, tr(ui::switchAndSave)}, {IDCANCEL, tr(ui::cancel)}}, IDCANCEL) != IDYES) return;
    // 模态对话框期间仍可能收到拔插通知，关闭后重新检查基准。
    if (!access_issue().empty()) return;
    auto active_dpi = draft->active_dpi;
    const auto& snapshot = base->snapshot;
    // 重新激活配置可能回到默认档位。保存其他字段时也显式保留该配置当前的运行档位。
    if (!active_dpi && !switch_mode && snapshot.active_sector == sector &&
        snapshot.dpi_index < dpi_text.size() && draft->dpi.values[snapshot.dpi_index]) active_dpi = snapshot.dpi_index;
    WriteRequest request{*base, *evidence, draft->patch(sector), active_dpi, {}, switch_mode};
    close_after_save = exit;
    status_text(ui::saving);
    start([this, request = std::move(request)] { return backend.write(request); }, true);
}

/**
 * 恢复目标取当前选定的板载配置。选择文件和确认操作只准备请求，工作线程仍须检查备份的
 * 设备归属和 CRC，并对当前原始字节做备份。失败或结果待核实时保留草稿与当前视图。
 */
void Window::restore() {
    if (checking_profile) {
        stop_preview([this, target = sector] { if (sector == target) restore(); });
        return;
    }
    if (busy || !base || !sector || !access_issue().empty() || (!draft && !damaged)) return;
    if (stop_preview([this] { restore(); })) return;
    std::filesystem::path path;
    try {
        modal = true;
        path = select_path(tr, hwnd, false, backup_directory());
        modal = false;
    } catch (const std::exception& e) {
        modal = false;
        status_text(ui::backupPickerFailed + widen(e.what()), Tone::warning);
        return;
    }
    if (path.empty()) return;
    const bool switch_mode = base->snapshot.mode != 1;
    auto prompt = tr(ui::restoreFrom) + path.filename().wstring() + tr(ui::restoreTarget) + std::to_wstring(sector) +
                  tr(ui::restoreBackUpFirst);
    if (dirty()) prompt += tr(ui::discardAfterRestore);
    if (switch_mode) prompt += tr(ui::switchOnRestore);
    if (ask(tr(ui::restoreProfile), prompt, {{IDYES, tr(ui::restoreAndActivate)}, {IDCANCEL, tr(ui::cancel)}}, IDCANCEL) != IDYES ||
        !confirm_unlisted_write() || !access_issue().empty()) return;
    Patch target;
    target.sector = sector;
    WriteRequest request{*base, *evidence, target, {}, path, switch_mode};
    status_text(ui::restoring);
    start([this, request = std::move(request)] { return backend.write(request); }, true);
}

/** 放弃编辑时采用最近读取的配置。已知连接状态过期时再发起一次只读读取。 */
void Window::discard() {
    if (!dirty() && !unverified_preview && !live_preview && !preview_job) return;
    if (stop_preview([this] { discard(); })) return;
    const bool follow = fresh && base && selected && active_profile_changed(base->snapshot, devices.at(*selected).snapshot);
    adopt(selected ? selected : devices.empty() ? std::nullopt : std::optional<std::size_t>(0), follow ? 0 : sector);
    status_text(ui::draftDiscarded, Tone::clean);
    render();
    if (!fresh) read();
}

/** 返回是否允许调用方直接离开草稿。保存选项启动异步事务，关闭由结果处理决定。 */
bool Window::abandon(std::wstring_view reason, bool offer_save) {
    if (!dirty()) return true;
    std::vector<std::pair<int, const wchar_t*>> choices;
    if (offer_save && access_issue().empty() && validation_issue().empty()) choices.emplace_back(IDYES, tr(ui::saveAndExit));
    choices.emplace_back(IDNO, tr(ui::discard));
    choices.emplace_back(IDCANCEL, tr(ui::cancel));
    auto description = std::wstring(reason) + tr(ui::unsavedProfile);
    if (offer_save && choices.size() == 2) {
        const auto issue = access_issue();
        description += L" " + (issue.empty() ? validation_issue() : issue);
    }
    const auto answer = ask(tr(ui::unsavedDraft), description, choices, IDCANCEL);
    if (answer == IDYES) save(true);
    return answer == IDNO;
}

/**
 * 写入期间记录退出请求，待事务结束再处理，避免关闭窗口打断提交或读回。
 * 托盘里有草稿时先恢复窗口并核对设备，保存、放弃和取消才有可操作的上下文。
 */
void Window::request_close() {
    if (modal) return;
    if (busy && !preview_job) {
        close_pending = true;
        status_text(ui::exitPending);
        return;
    }
    // 从托盘取消退出后也应回到可操作窗口；真正恢复窗口时再核对设备。
    if ((hidden || IsIconic(hwnd)) && dirty()) {
        open();
        if (busy) { close_pending = true; return; }
    }
    if (abandon(tr(ui::beforeExit), true) &&
        !stop_preview([this] { DestroyWindow(hwnd); })) DestroyWindow(hwnd);
}

/** 关闭按钮应用用户偏好。每次询问时沿用原有两项选择，托盘退出始终走草稿确认。 */
void Window::close_window() {
    if (modal || after_preview) return;
    auto action = close_action;
    if (action == CloseAction::ask) {
        CloseChoice decision{*this, DialogAppearance(color)};
        modal = true;
        const auto choice = DialogBoxParamW(instance, L"CLOSE_DIALOG", hwnd, close_choice_proc,
                                            reinterpret_cast<LPARAM>(&decision));
        modal = false;
        if (choice == -1) status_text(ui::closeDialogFailed, Tone::warning);
        if (choice != IDYES && choice != IDNO) return;
        action = choice == IDYES ? CloseAction::exit : CloseAction::tray;
        if (decision.remember) {
            close_action = action;
            if (!backend.remember_close(action)) status_text(ui::sessionClosePreference, Tone::warning);
        }
    }
    if (action == CloseAction::exit) request_close();
    else minimize(action == CloseAction::taskbar_and_tray);
}

/** 配置确认窗口使用显式动作按钮。模态期间仍处理连接变化，但屏蔽主窗口的编辑命令。 */
int Window::ask(std::wstring_view title_text, std::wstring_view description,
                const std::vector<std::pair<int, const wchar_t*>>& choices, int default_id,
                int primary_id, int danger_id) {
    if (confirm_override) return confirm_override(title_text, description);
    Confirmation confirmation{*this, DialogAppearance(color), std::wstring(title_text), std::wstring(description),
                              choices, default_id, primary_id, danger_id};
    modal = true;
    const auto result = DialogBoxParamW(instance, L"CONFIRM_DIALOG", hwnd, confirm_proc,
                                        reinterpret_cast<LPARAM>(&confirmation));
    modal = false;
    if (result == -1) {
        status_text(ui::confirmDialogFailed, Tone::warning);
        return IDCANCEL;
    }
    return static_cast<int>(result);
}

/** 用系统通知失效当前读数。无线休眠或不改变 USB 端点的变化由显式读取及事务复查覆盖。 */
void Window::connection_changed() {
    ++connection_epoch;
    fresh = false;
    queued_preview.reset();
    next_battery_check = 0;
    if (hidden) { update_tray_tip(); return; }
    if (!busy) status_text(ui::reloadAfterChange, Tone::warning);
    render();
}

/** 托盘菜单和悬停提示共用当前设备的有效电量；读数失效时移除旧百分比。 */
std::wstring Window::tray_tip() const {
    const auto charge = fresh && selected ? devices.at(*selected).battery : std::nullopt;
    return tr(ui::battery) + (charge ? std::to_wstring(charge->percent) +
        (charge->charging ? tr(ui::chargingTip) : L"%") : std::wstring(tr(ui::batteryUnknown)));
}

void Window::update_tray_tip() {
    if (!has_tray) return;
    const auto tip = tray_tip();
    if (tip == published_tray_tip) return;
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = hwnd;
    icon.uID = 1;
    icon.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcscpy_s(icon.szTip, tip.c_str());
    if (Shell_NotifyIconW(NIM_MODIFY, &icon)) published_tray_tip = tip;
}

/** 使用版本 4 的通知区回调统一接收鼠标和键盘操作。添加不完整时清理图标。 */
bool Window::add_tray() {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = hwnd;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = tray_event;
    icon.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    const auto tip = tray_tip();
    wcscpy_s(icon.szTip, tip.c_str());
    has_tray = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    if (has_tray) {
        icon.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &icon)) { remove_tray(); return false; }
        published_tray_tip = tip;
    }
    return has_tray;
}

void Window::remove_tray() {
    if (!has_tray) return;
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = hwnd;
    icon.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &icon);
    has_tray = false;
}

/**
 * 先建立通知区入口，再隐藏窗口，避免 Explorer 暂不可用时无法找回应用。
 * 隐藏后保留最近读回和草稿，释放实物图。托盘切换在执行前重新核对设备。
 */
void Window::minimize(bool keep_taskbar) {
    if (modal || hidden) return;
    if (stop_preview([this, keep_taskbar] { minimize(keep_taskbar); })) return;
    const bool tray_available = has_tray || add_tray();
    if (!tray_available) status_text(ui::trayUnavailable, Tone::warning);
    hidden = tray_available && !keep_taskbar;
    ShowWindow(hwnd, hidden ? SW_HIDE : SW_SHOWMINNOACTIVE);
    // 后台无需保留实物图，重新打开按键页时再加载位图。
    release_photos();
}

/** 托盘或任务栏恢复后重新核对设备；唤起已经打开的窗口只请求前台焦点。 */
void Window::open() {
    if (modal) return;
    const bool restoring = hidden || IsIconic(hwnd);
    hidden = false;
    if (!has_tray) add_tray();
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    else ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    if (restoring) read();
    check_update(false);
}

void Window::check_update(bool manual) {
    const auto now = std::time(nullptr);
    if (pending_update.valid() || (!manual && !updates.due(now))) return;
    try {
        std::packaged_task<ReleaseResult()> task(lookup_release);
        auto result = task.get_future();
        // 网络线程只拥有请求和结果。窗口可立即退出，迟到的消息不携带指针或资源。
        std::thread([task = std::move(task), target = hwnd]() mutable {
            task();
            PostMessageW(target, update_done, 0, 0);
        }).detach();
        pending_update = std::move(result);
        updates.last_attempt = now;
        backend.remember_update_attempt(now);
        update_message = ui::checkingRelease;
    } catch (const std::system_error&) {
        update_message = ui::updateStartFailed;
    }
    render();
}

void Window::finish_update() {
    if (!pending_update.valid() || pending_update.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto result = pending_update.get();
        update_message = std::move(result.error);
        if (update_message.empty()) {
            updates.latest_tag = std::move(result.tag);
            backend.remember_release(updates.latest_tag);
            update_available = newer_release(updates.latest_tag);
            if (!update_available) update_message = ui::upToDate;
        }
    } catch (const std::exception&) {
        update_message = ui::updateFailed;
    }
    render();
}

namespace {
constexpr UINT open_item = 1, exit_item = 2, battery_item = 3, dpi_first = 10, profile_first = 20;
constexpr UINT profile_check_interval = 2000;
}

void Window::clear_tray_menu() const {
    tray_items.clear();
    if (tray_font) { DeleteObject(tray_font); tray_font = nullptr; }
    if (tray_bold_font) { DeleteObject(tray_bold_font); tray_bold_font = nullptr; }
    if (tray_theme) { CloseThemeData(tray_theme); tray_theme = nullptr; }
    tray_item_height = 0;
    tray_dpi = 0;
}

/**
 * 原生主题文本菜单在 Windows 11 上会为右侧预留远宽于左侧的空白。
 * 改用自绘菜单项并保留系统主题部件绘制，使最长项两侧的留白、勾选和子菜单箭头对称。
 * 菜单显示设备最新读回的配置，编辑基准可能仍属于有未保存修改的旧配置。
 */
HMENU Window::create_tray_menu(std::optional<POINT> anchor) const {
    clear_tray_menu();
    const auto can_switch = !busy && base && !damaged && access_issue().empty();
    const auto* live = fresh && selected ? &devices.at(*selected).snapshot : nullptr;
    const std::uint16_t active = live && live->mode == 1 ? live->active_sector : 0;
    std::vector<std::uint16_t> available;
    std::optional<ProfileSettings> settings;
    if (live) {
        try {
            validate_snapshot(*live);
            available = enabled_profiles(*live);
            if (std::find(available.begin(), available.end(), active) != available.end())
                settings = profile_settings(*live, active);
        } catch (const Error&) {
            // 无法解析的板载数据没有可供菜单切换的档位。
        }
    }

    tray_dpi = menu_target_dpi(hwnd, anchor);
    tray_theme = open_menu_theme(hwnd, tray_dpi);
    auto menu_font = menu_metrics_for_dpi(tray_dpi).lfMenuFont;
    tray_font = CreateFontIndirectW(&menu_font);
    menu_font.lfWeight = FW_BOLD;
    tray_bold_font = CreateFontIndirectW(&menu_font);

    const auto scale_menu = [this](int logical) { return MulDiv(logical, static_cast<int>(tray_dpi), 96); };
    int width_bias = scale_menu(14);
    int padding = scale_menu(30);
    tray_item_height = scale_menu(24);

    if (const auto dc = GetDC(hwnd)) {
        const auto old = tray_font ? SelectObject(dc, tray_font) : nullptr;
        TEXTMETRICW text_metrics{};
        GetTextMetricsW(dc, &text_metrics);
        // user32 会按菜单字体的 2 个平均字符宽度自动扩充 MFT_OWNERDRAW 的 itemWidth。
        SIZE alphabet{};
        GetTextExtentPoint32W(dc, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52, &alphabet);
        width_bias = 2 * ((static_cast<int>(alphabet.cx) / 26 + 1) / 2);

        SIZE check_size{system_metric_for_dpi(SM_CXMENUCHECK, tray_dpi), system_metric_for_dpi(SM_CYMENUCHECK, tray_dpi)};
        SIZE sub_size = check_size;
        if (tray_theme) {
            GetThemePartSize(tray_theme, dc, MENU_POPUPCHECK, MC_CHECKMARKNORMAL, nullptr, TS_TRUE, &check_size);
            GetThemePartSize(tray_theme, dc, MENU_POPUPSUBMENU, MSM_NORMAL, nullptr, TS_TRUE, &sub_size);
        }
        padding = std::max({scale_menu(30), static_cast<int>(check_size.cx) + scale_menu(12),
                            static_cast<int>(sub_size.cx) + scale_menu(16)});
        tray_item_height = std::max({static_cast<int>(text_metrics.tmHeight) + scale_menu(7),
                                     static_cast<int>(check_size.cy) + scale_menu(6), scale_menu(22)});
        if (tray_font) SelectObject(dc, old);
        ReleaseDC(hwnd, dc);
    }

    struct MenuSpec {
        UINT id;
        std::wstring text;
        UINT state;
        HMENU submenu = nullptr;
    };
    const auto build_menu = [&](HMENU target, const std::vector<MenuSpec>& entries) {
        int max_text_width = 0;
        if (const auto dc = GetDC(hwnd)) {
            for (const auto& entry : entries) {
                const auto font = (entry.state & MFS_DEFAULT) && tray_bold_font ? tray_bold_font : tray_font;
                const auto old = font ? SelectObject(dc, font) : nullptr;
                SIZE extent{};
                GetTextExtentPoint32W(dc, entry.text.c_str(), static_cast<int>(entry.text.size()), &extent);
                max_text_width = std::max(max_text_width, static_cast<int>(extent.cx));
                if (font) SelectObject(dc, old);
            }
            ReleaseDC(hwnd, dc);
        }
        for (const auto& entry : entries) {
            tray_items.push_back({entry.text, max_text_width, padding, width_bias, entry.submenu != nullptr});
            MENUITEMINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_DATA | MIIM_STRING | (entry.submenu ? MIIM_SUBMENU : 0);
            info.fType = MFT_OWNERDRAW;
            info.fState = entry.state;
            info.wID = entry.id;
            info.hSubMenu = entry.submenu;
            info.dwItemData = reinterpret_cast<ULONG_PTR>(&tray_items.back());
            info.dwTypeData = tray_items.back().text.data();
            if (!InsertMenuItemW(target, GetMenuItemCount(target), TRUE, &info)) return false;
        }
        return true;
    };

    HMENU menu = CreatePopupMenu();
    if (!menu) {
        clear_tray_menu();
        return nullptr;
    }

    std::vector<MenuSpec> entries;
    entries.push_back({open_item, tr(ui::openEditor), static_cast<UINT>(MFS_ENABLED | MFS_DEFAULT)});
    // 原生主题会将禁用菜单项绘成灰色。此行使用普通正文色，选择时只关闭菜单。
    entries.push_back({battery_item, tray_tip(), static_cast<UINT>(MFS_ENABLED)});
    for (std::uint8_t i = 0; i < dpi_text.size(); ++i) {
        const auto value = settings ? settings->dpi.values[i] : 0;
        const auto label = tr(ui::trayStage) + std::to_wstring(i + 1) + tr(ui::trayStageDivider) + (value ? std::to_wstring(value) : L"—");
        const auto state = static_cast<UINT>((can_switch && value ? MFS_ENABLED : MFS_DISABLED) |
                                             (settings && live->dpi_index == i ? MFS_CHECKED : MFS_UNCHECKED));
        entries.push_back({static_cast<UINT>(dpi_first + i), label, state});
    }

    HMENU submenu = CreatePopupMenu();
    if (submenu) {
        std::vector<MenuSpec> sub_entries;
        for (const auto profile : available) {
            const auto state = static_cast<UINT>((can_switch ? MFS_ENABLED : MFS_DISABLED) |
                                                 (active == profile ? MFS_CHECKED : MFS_UNCHECKED));
            sub_entries.push_back({static_cast<UINT>(profile_first + profile),
                                   tr(ui::profile) + std::to_wstring(profile), state});
        }
        if (available.empty()) sub_entries.push_back({0, tr(ui::noTrayProfiles), static_cast<UINT>(MFS_DISABLED)});
        if (build_menu(submenu, sub_entries)) entries.push_back({0, tr(ui::switchProfile), static_cast<UINT>(MFS_ENABLED), submenu});
        else {
            DestroyMenu(submenu);
            submenu = nullptr;
        }
    }
    entries.push_back({exit_item, tr(ui::exitTray), static_cast<UINT>(MFS_ENABLED)});

    if (!build_menu(menu, entries)) {
        // 插入子菜单后由父菜单负责销毁；构建中途失败时，未插入的子菜单仍需单独释放。
        if (submenu && GetSubMenu(menu, static_cast<int>(entries.size()) - 2) != submenu)
            DestroyMenu(submenu);
        DestroyMenu(menu);
        clear_tray_menu();
        return nullptr;
    }
    SetMenuDefaultItem(menu, open_item, FALSE);
    return menu;
}

void Window::measure_tray_item(MEASUREITEMSTRUCT& item) const {
    if (item.CtlType != ODT_MENU) return;
    const auto* entry = reinterpret_cast<const TrayMenuItem*>(item.itemData);
    if (!entry) return;
    const int target_width = 2 * entry->padding + entry->max_text_width;
    item.itemWidth = static_cast<UINT>(std::max(1, target_width - entry->width_bias));
    item.itemHeight = static_cast<UINT>(std::max(1, tray_item_height));
}

void Window::draw_tray_item(const DRAWITEMSTRUCT& item) const {
    if (item.CtlType != ODT_MENU) return;
    const auto* entry = reinterpret_cast<const TrayMenuItem*>(item.itemData);
    if (!entry) return;
    const HDC dc = item.hDC;
    const RECT rc = item.rcItem;
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
    const bool checked = (item.itemState & ODS_CHECKED) != 0;
    const bool is_default = (item.itemState & ODS_DEFAULT) != 0;
    const bool no_focus = (item.itemState & ODS_NOFOCUSRECT) != 0;

    // 即使系统对菜单宽度做了微调，也把剩余空白均分到文本区域两侧，保持左右对称。
    const int client_width = static_cast<int>(rc.right - rc.left);
    const int left_pad = std::max(0, (client_width - entry->max_text_width) / 2);
    const int right_pad = std::max(0, client_width - entry->max_text_width - left_pad);
    const RECT text_rc{rc.left + left_pad, rc.top, rc.right - right_pad, rc.bottom};
    const auto scale_menu = [this](int logical) {
        return MulDiv(logical, static_cast<int>(tray_dpi ? tray_dpi : 96), 96);
    };
    const auto font = is_default && tray_bold_font ? tray_bold_font : tray_font;

    if (tray_theme) {
        const int item_state = disabled ? (selected ? MPI_DISABLEDHOT : MPI_DISABLED) : (selected ? MPI_HOT : MPI_NORMAL);
        FillRect(dc, &rc, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        if (selected) {
            constexpr int win11_hot_part = 27;   // MENU_POPUPITEM_FOCUSABLE
            constexpr int win11_focus_part = 26; // MENU_POPUPITEMKBFOCUS
            const bool modern = IsThemePartDefined(tray_theme, win11_hot_part, item_state) != FALSE;
            RECT item_rc = rc;
            if (modern) {
                // Windows 11 主题的 part 26/27 外角预烘了 #F9F9F9 底色，纯白背景上改画圆角高亮底色避免角部色差。
                InflateRect(&item_rc, -scale_menu(3), -1);
                const COLORREF hover_fill = disabled ? RGB(246, 246, 246) : RGB(240, 240, 240);
                const COLORREF hover_border = !no_focus
                    ? (disabled ? RGB(176, 176, 176) : RGB(128, 128, 128))
                    : hover_fill;
                const int diameter = scale_menu(8);
                const auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
                const auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
                SetDCBrushColor(dc, hover_fill);
                SetDCPenColor(dc, hover_border);
                RoundRect(dc, item_rc.left, item_rc.top, item_rc.right, item_rc.bottom, diameter, diameter);
                SelectObject(dc, old_pen);
                SelectObject(dc, old_brush);
            } else {
                DrawThemeBackground(tray_theme, dc, MENU_POPUPITEM, item_state, &item_rc, nullptr);
                if (!no_focus && IsThemePartDefined(tray_theme, win11_focus_part, 1))
                    DrawThemeBackground(tray_theme, dc, win11_focus_part, 1, &item_rc, nullptr);
            }
        }
        if (checked) {
            SIZE check_size{};
            GetThemePartSize(tray_theme, dc, MENU_POPUPCHECK, MC_CHECKMARKNORMAL, nullptr, TS_TRUE, &check_size);
            const int left = rc.left + (left_pad - static_cast<int>(check_size.cx)) / 2 - scale_menu(1);
            const int top = (rc.top + rc.bottom - static_cast<int>(check_size.cy)) / 2;
            const RECT check_rc{left, top, left + static_cast<int>(check_size.cx), top + static_cast<int>(check_size.cy)};
            DrawThemeBackground(tray_theme, dc, MENU_POPUPCHECKBACKGROUND,
                                disabled ? MCB_DISABLED : MCB_NORMAL, &check_rc, nullptr);
            DrawThemeBackground(tray_theme, dc, MENU_POPUPCHECK,
                                disabled ? MC_CHECKMARKDISABLED : MC_CHECKMARKNORMAL, &check_rc, nullptr);
        }
        const auto old_font = font ? SelectObject(dc, font) : nullptr;
        RECT draw_text_rc = text_rc;
        DrawThemeText(tray_theme, dc, MENU_POPUPITEM, item_state, entry->text.c_str(), -1,
                      DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX, 0, &draw_text_rc);
        if (font) SelectObject(dc, old_font);
        if (entry->has_submenu) {
            SIZE sub_size{};
            GetThemePartSize(tray_theme, dc, MENU_POPUPSUBMENU, MSM_NORMAL, nullptr, TS_TRUE, &sub_size);
            MARGINS sub_margins{};
            const int bias = SUCCEEDED(GetThemeMargins(tray_theme, dc, MENU_POPUPSUBMENU, MSM_NORMAL,
                                                       TMT_CONTENTMARGINS, nullptr, &sub_margins))
                ? (sub_margins.cxRightWidth - sub_margins.cxLeftWidth) / 2 : 0;
            const int left = rc.right - (right_pad + static_cast<int>(sub_size.cx)) / 2 + bias;
            const int top = (rc.top + rc.bottom - static_cast<int>(sub_size.cy)) / 2;
            const RECT arrow_rc{left, top, left + static_cast<int>(sub_size.cx), top + static_cast<int>(sub_size.cy)};
            DrawThemeBackground(tray_theme, dc, MENU_POPUPSUBMENU,
                                disabled ? MSM_DISABLED : MSM_NORMAL, &arrow_rc, nullptr);
            // 阻止 user32 在 WM_DRAWITEM 返回后补绘旧式三角箭头，保留上面绘制的主题箭头。
            ExcludeClipRect(dc, rc.right - right_pad, rc.top, rc.right, rc.bottom);
        }
        return;
    }

    const COLORREF fg = GetSysColor(disabled ? COLOR_GRAYTEXT : selected ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT);
    FillRect(dc, &rc, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_MENU));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    const auto old_font = font ? SelectObject(dc, font) : nullptr;
    RECT draw_text_rc = text_rc;
    DrawTextW(dc, entry->text.c_str(), -1, &draw_text_rc, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    if (font) SelectObject(dc, old_font);
    const auto pen = CreatePen(PS_SOLID, std::max(1, scale_menu(1)), fg);
    const auto old_pen = pen ? SelectObject(dc, pen) : nullptr;
    if (checked) {
        const int cx = rc.left + left_pad / 2;
        const int cy = (rc.top + rc.bottom) / 2;
        const POINT pts[3]{
            {cx - scale_menu(4), cy},
            {cx - scale_menu(1), cy + scale_menu(3)},
            {cx + scale_menu(4), cy - scale_menu(3)}
        };
        Polyline(dc, pts, 3);
    }
    if (entry->has_submenu) {
        const int cx = rc.right - right_pad / 2;
        const int cy = (rc.top + rc.bottom) / 2;
        const POINT pts[3]{
            {cx - scale_menu(2), cy - scale_menu(4)},
            {cx + scale_menu(2), cy},
            {cx - scale_menu(2), cy + scale_menu(4)}
        };
        Polyline(dc, pts, 3);
        ExcludeClipRect(dc, rc.right - right_pad, rc.top, rc.right, rc.bottom);
    }
    if (pen) {
        SelectObject(dc, old_pen);
        DeleteObject(pen);
    }
}

bool Window::near_tray_click(POINT point) const {
    const UINT active_dpi = tray_dpi ? tray_dpi : dpi;
    const int pad_x = std::max(GetSystemMetrics(SM_CXDOUBLECLK), MulDiv(16, static_cast<int>(active_dpi), 96));
    const int pad_y = std::max(GetSystemMetrics(SM_CYDOUBLECLK), MulDiv(16, static_cast<int>(active_dpi), 96));
    return std::abs(point.x - tray_left_click_point.x) <= pad_x &&
           std::abs(point.y - tray_left_click_point.y) <= pad_y;
}

void Window::mark_ignore_tray_left_up() {
    ignore_tray_left_up = true;
    ignore_tray_left_up_until = GetTickCount64() + std::max<ULONGLONG>(GetDoubleClickTime(), 500);
}

bool Window::consume_ignore_tray_left_up() {
    const bool active = std::exchange(ignore_tray_left_up, false) && GetTickCount64() <= ignore_tray_left_up_until;
    ignore_tray_left_up_until = 0;
    return active;
}

bool Window::handle_tray_menu_message(const MSG& msg) {
    if (!in_tray_menu || !tray_menu_from_left_click) return false;
    if (msg.message != WM_LBUTTONDOWN && msg.message != WM_NCLBUTTONDOWN && msg.message != WM_LBUTTONDBLCLK)
        return false;
    if (point_in_popup_menu(msg.pt) || !near_tray_click(msg.pt)) return false;
    // 左键再次落回托盘图标区域时屏蔽随后的 WM_LBUTTONUP，避免菜单关闭后立刻重开。
    mark_ignore_tray_left_up();
    if (msg.message == WM_LBUTTONDBLCLK || GetTickCount64() - tray_left_click_tick <= GetDoubleClickTime()) {
        tray_double_clicked = true;
        EndMenu();
        PostMessageW(hwnd, WM_CANCELMODE, 0, 0);
        return true;
    }
    return false;
}

/** 打开菜单时在同一次设备会话核对配置和电量，再显示菜单。后台空闲时无需轮询。 */
void Window::tray_menu(POINT point, bool refresh) {
    if (modal || pending_tray_menu) return;
    if (refresh) {
        pending_tray_menu = point;
        if (!busy) {
            if (!fresh || !selected) read();
            else check_profile(true);
        }
        if (busy) return;
        pending_tray_menu.reset();
    }
    const bool from_left = std::exchange(pending_tray_from_left, false);
    const auto click_tick = pending_tray_click_tick;
    const auto click_point = pending_tray_click_point;
    if (point.x == -1 && point.y == -1) GetCursorPos(&point);
    const auto menu = create_tray_menu(point);
    if (!menu) return;
    const std::uint16_t active = fresh && selected ? devices.at(*selected).snapshot.active_sector : 0;
    SetForegroundWindow(hwnd);
    modal = true;
    in_tray_menu = true;
    tray_menu_from_left_click = from_left;
    tray_left_click_tick = click_tick;
    tray_left_click_point = click_point;
    tray_double_clicked = false;
    const TrayMenuHook menu_hook(tray_theme != nullptr, from_left ? this : nullptr);
    const auto command = static_cast<UINT>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                                            point.x, point.y, hwnd, nullptr));
    in_tray_menu = false;
    modal = false;
    tray_menu_from_left_click = false;
    DestroyMenu(menu);
    clear_tray_menu();
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (std::exchange(tray_double_clicked, false) || command == open_item) open();
    else if (command == exit_item) request_close();
    else if (command >= dpi_first && command < dpi_first + dpi_text.size())
        switch_runtime(active, static_cast<std::uint8_t>(command - dpi_first));
    else if (command > profile_first) switch_runtime(static_cast<std::uint16_t>(command - profile_first), {});
    else {
        NOTIFYICONDATAW icon{};
        icon.cbSize = sizeof(icon);
        icon.hWnd = hwnd;
        icon.uID = 1;
        Shell_NotifyIconW(NIM_SETFOCUS, &icon);
    }
}

/** 托盘立即切换设备已保存的设置，独立于主界面草稿。 */
void Window::switch_runtime(std::uint16_t target, std::optional<std::uint8_t> dpi_slot) {
    if (modal || (busy && !preview_job) || !base || damaged || !access_issue().empty()) return;
    if (stop_preview([this, target, dpi_slot] { switch_runtime(target, dpi_slot); })) return;
    const bool switch_mode = base->snapshot.mode != 1;
    if (switch_mode && (dpi_slot || ask(tr(ui::useOnboard), tr(ui::switchOnboard),
                                      {{IDYES, tr(ui::switchProfile)}, {IDCANCEL, tr(ui::cancel)}}, IDCANCEL) != IDYES)) return;
    if (!confirm_unlisted_write() || !access_issue().empty()) return;
    status_text(ui::switching);
    start([this, device = *base, record = *evidence, target, dpi_slot, switch_mode] {
        return RuntimeSelection{backend.switch_runtime(device, record, target, dpi_slot, switch_mode),
                                !dpi_slot.has_value()};
    }, true);
}

/**
 * 从无滚动条时的客户区计算两个方向，避免一条滚动条挤出的空间让另一条在放大后残留。
 * 变更滚动条会同步触发 WM_SIZE，由外层布局统一摆放控件。
 */
void Window::update_scrollbars() {
    RECT client{};
    GetClientRect(hwnd, &client);
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    static const auto metrics = dpi_api<int(WINAPI*)(int, UINT)>("GetSystemMetricsForDpi");
    static const auto get_dpi = dpi_api<UINT(WINAPI*)(HWND)>("GetDpiForWindow");
    const auto frame_dpi = get_dpi ? get_dpi(hwnd) : system_dpi();
    const int bar_width = metrics ? metrics(SM_CXVSCROLL, frame_dpi) : GetSystemMetrics(SM_CXVSCROLL);
    const int bar_height = metrics ? metrics(SM_CYHSCROLL, frame_dpi) : GetSystemMetrics(SM_CYHSCROLL);
    const int width = client.right + (style & WS_VSCROLL ? bar_width : 0);
    const int height = client.bottom + (style & WS_HSCROLL ? bar_height : 0);
    const bool narrow = width < scale(min_client_width), short_view = height < scale(min_client_height);
    const bool horizontal = narrow || (short_view && width - bar_width < scale(min_client_width));
    const bool vertical = short_view || (narrow && height - bar_height < scale(min_client_height));
    auto sync = [&](int bar, int minimum, int available, int& offset, bool visible) {
        const auto page = visible ? std::clamp(MulDiv(available, 96, static_cast<int>(dpi)), 1, minimum - 1) : minimum;
        const SCROLLINFO info{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS, 0,
                              minimum - 1, static_cast<UINT>(page), offset, 0};
        offset = SetScrollInfo(hwnd, bar, &info, TRUE);
    };
    updating_scrollbars = true;
    sync(SB_HORZ, min_client_width, width - (vertical ? bar_width : 0), scroll_x, horizontal);
    sync(SB_VERT, min_client_height, height - (horizontal ? bar_height : 0), scroll_y, vertical);
    updating_scrollbars = false;
}

/**
 * 设备和电源事件只让缓存失效，并用连接代数识别跨拔插返回的旧结果。
 * 仅在主窗口可见且未最小化时定时检查生效槽位，隐藏后由托盘交互触发读取。
 */
LRESULT Window::dispatch(UINT message_id, WPARAM w, LPARAM l) {
    if (message_id == open_message) {
        pending_tray_menu.reset();
        pending_tray_from_left = false;
        open();
        return 0;
    }
    if (message_id == taskbar_created) {
        has_tray = false;
        if (!add_tray() && hidden) open();
        return 0;
    }
    switch (message_id) {
    case WM_CREATE: {
        static const auto get_dpi = dpi_api<UINT(WINAPI*)(HWND)>("GetDpiForWindow");
        dpi = get_dpi ? get_dpi(hwnd) : system_dpi();
        if (!dpi) dpi = 96;
        theme();
        create_view();
        GUID hid_guid{};
        HidD_GetHidGuid(&hid_guid);
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        filter.dbcc_classguid = hid_guid;
        device_notice = RegisterDeviceNotificationW(hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        return 0;
    }
    case WM_NOTIFY: {
        auto* info = reinterpret_cast<NMHDR*>(l);
        if (info && info->code == TTN_GETDISPINFOW) {
            auto* tip = reinterpret_cast<NMTTDISPINFOW*>(l);
            const auto target = reinterpret_cast<HWND>(info->idFrom);
            tip->lpszText = const_cast<wchar_t*>(tr(target == control(settings_id) ? ui::settings : ui::repository));
            return 0;
        }
        break;
    }
    case WM_DEVICECHANGE:
        if ((w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE) && l) {
            auto* info = reinterpret_cast<const DEV_BROADCAST_DEVICEINTERFACE_W*>(l);
            if (info->dbcc_devicetype != DBT_DEVTYP_DEVICEINTERFACE) break;
            constexpr std::wstring_view prefix = L"vid_046d&pid_";
            if (const auto* match = StrStrIW(info->dbcc_name, prefix.data())) {
                const auto* start = match + prefix.size();
                wchar_t* end = nullptr;
                const auto pid = std::wcstoul(start, &end, 16);
                if (end == start + 4 && mouse_usb_connection(0x046d, static_cast<std::uint16_t>(pid)))
                    connection_changed();
            }
        }
        break;
    case WM_POWERBROADCAST:
        if (w == PBT_APMRESUMEAUTOMATIC) connection_changed();
        return TRUE;
    case WM_SHOWWINDOW:
        if (w) SetTimer(hwnd, profile_timer, profile_check_interval, nullptr);
        else KillTimer(hwnd, profile_timer);
        break;
    case WM_TIMER:
        if (w == profile_timer) {
            if (!hidden && !IsIconic(hwnd) && dragging < 0) check_profile();
            return 0;
        }
        break;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        theme();
        render();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_DPICHANGED: {
        dpi = LOWORD(w);
        const auto& rect = *reinterpret_cast<const RECT*>(l);
        SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        set_fonts();
        layout_view();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        RECT rect{0, 0, scale(min_client_width), scale(min_client_height)};
        adjust_window_rect(rect, dpi);
        auto& info = *reinterpret_cast<MINMAXINFO*>(l);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
            info.ptMinTrackSize = {std::min(rect.right - rect.left, monitor.rcWork.right - monitor.rcWork.left),
                                   std::min(rect.bottom - rect.top, monitor.rcWork.bottom - monitor.rcWork.top)};
        return 0;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) layout_view();
        return 0;
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_MINIMIZE) { minimize(); return 0; }
        if ((w & 0xfff0) == SC_RESTORE && IsIconic(hwnd)) { open(); return 0; }
        break;
    case WM_HSCROLL:
    case WM_VSCROLL:
        if (!l) { scroll_view(message_id == WM_HSCROLL ? SB_HORZ : SB_VERT, LOWORD(w)); return 0; }
        break;
    case WM_MOUSEWHEEL:
        if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VSCROLL) {
            wheel_delta += GET_WHEEL_DELTA_WPARAM(w);
            while (std::abs(wheel_delta) >= WHEEL_DELTA) {
                scroll_view(SB_VERT, wheel_delta > 0 ? SB_LINEUP : SB_LINEDOWN);
                wheel_delta += wheel_delta > 0 ? -WHEEL_DELTA : WHEEL_DELTA;
            }
            return 0;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        paint_background(dc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        auto dc = reinterpret_cast<HDC>(w);
        const auto child = reinterpret_cast<HWND>(l);
        const auto id = GetDlgCtrlID(child);
        if (id >= dpi_value_first && id < dpi_value_first + 5) {
            const auto index = static_cast<unsigned>(id - dpi_value_first);
            const bool read_only = !IsWindowEnabled(child) || (GetWindowLongPtrW(child, GWL_STYLE) & ES_READONLY);
            const auto face = read_only ? color.read_only : color.field;
            SetTextColor(dc, dpi_tint(index));
            SetBkColor(dc, face);
            SetDCBrushColor(dc, face);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        const bool field = message_id != WM_CTLCOLORSTATIC;
        const auto label = std::find(dpi_labels.begin(), dpi_labels.end(), child);
        const auto state = std::find(dpi_states.begin(), dpi_states.end(), child);
        const bool dpi_card_label = label != dpi_labels.end() || state != dpi_states.end();
        const bool panel = child == page_title || child == page_hint || child == mapping_current ||
            child == mapping_preview || child == rate_current || child == modifier_label ||
            child == close_label || child == language_label || child == settings_notice || child == evidence_label ||
            child == evidence_status || child == evidence_directory || child == evidence_help ||
            child == version_label || child == update_status;
        COLORREF text_color = color.text;
        if (state != dpi_states.end()) {
            const auto index = static_cast<std::size_t>(state - dpi_states.begin());
            text_color = !dpi_valid[index] ? color.warning :
                draft && !draft->dpi.values[index] ? color.disabled :
                applied_dpi_slot() == index && !color.high_contrast ? color.accent : color.secondary;
        } else if (label != dpi_labels.end()) text_color = dpi_tint(static_cast<unsigned>(label - dpi_labels.begin()));
        else if (child == this->message) text_color = status_warning || dirty() ? color.warning :
            tone == Tone::ok || tone == Tone::clean ? color.ok : color.secondary;
        else if (child == settings_notice) text_color = color.warning;
        else if (child == summary || child == page_hint || child == device_label || child == profile_label ||
                 child == evidence_status || child == evidence_directory || child == evidence_help ||
                 child == update_status) text_color = color.secondary;
        SetTextColor(dc, text_color);
        if (dpi_card_label) {
            const auto card_index = static_cast<unsigned>(
                label != dpi_labels.end() ? label - dpi_labels.begin() : state - dpi_states.begin());
            const auto card_face = dpi_card_surface(card_index);
            SetBkColor(dc, card_face);
            SetDCBrushColor(dc, card_face);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        if (!field && panel) {
            const bool dpi_page = shows_dpi_page();
            SetBkColor(dc, dpi_page ? color.dpi_panel : color.panel);
            return reinterpret_cast<LRESULT>(dpi_page ? dpi_panel_brush : panel_brush);
        }
        SetBkColor(dc, field ? color.field : color.bg);
        return reinterpret_cast<LRESULT>(field ? field_brush : bg_brush);
    }
    case WM_MEASUREITEM: {
        auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (item.CtlType == ODT_MENU) { measure_tray_item(item); return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if (item.CtlType == ODT_MENU) { draw_tray_item(item); return TRUE; }
        // 收起的组合框由自身画完整外框，原生列表项继续在此绘制。
        if (item.CtlType == ODT_COMBOBOX && (item.itemState & ODS_COMBOBOXEDIT))
            InvalidateRect(item.hwndItem, nullptr, FALSE);
        else draw_item(item, color);
        return TRUE;
    }
    case WM_COMMAND:
        input(LOWORD(w), HIWORD(w));
        return 0;
    case work_done: accept_result(); return 0;
    case update_done: finish_update(); return 0;
    case tray_event: {
        const POINT point{GET_X_LPARAM(w), GET_Y_LPARAM(w)};
        const auto notice = LOWORD(l);
        if (modal) {
            if (!in_tray_menu) return 0;
            const auto now = GetTickCount64();
            const auto click_pt = tray_click_point(point, tray_dpi ? tray_dpi : dpi);
            if (notice == WM_LBUTTONDBLCLK || notice == NIN_KEYSELECT ||
                (notice == WM_LBUTTONDOWN && tray_menu_from_left_click &&
                 now - tray_left_click_tick <= GetDoubleClickTime() && near_tray_click(click_pt))) {
                show_combo_focus = notice == NIN_KEYSELECT;
                tray_double_clicked = true;
                if (notice != NIN_KEYSELECT) mark_ignore_tray_left_up();
                EndMenu();
                PostMessageW(hwnd, WM_CANCELMODE, 0, 0);
            } else if (notice == WM_LBUTTONUP && tray_menu_from_left_click && near_tray_click(click_pt)) {
                mark_ignore_tray_left_up();
            }
            return 0;
        }
        switch (notice) {
        case WM_MOUSEMOVE:
        case NIN_POPUPOPEN:
            // 悬停复用串行读取通道，托盘空闲时没有电量轮询。冷启动时首次悬停才发现设备。
            if (!busy && GetTickCount64() >= next_battery_check) {
                next_battery_check = GetTickCount64() + battery_cache_ms;
                if (fresh && selected) check_profile(true);
                else if (!dirty() && !live_preview && !unverified_preview) read();
            }
            break;
        case WM_LBUTTONDOWN:
            ignore_tray_left_up = false;
            ignore_tray_left_up_until = 0;
            tray_left_down_tick = GetTickCount64();
            tray_left_down_point = tray_click_point(point, dpi);
            break;
        case WM_LBUTTONUP: {
            if (consume_ignore_tray_left_up()) break;
            show_combo_focus = false;
            const auto now = GetTickCount64();
            const bool recent_down = tray_left_down_tick != 0 && now - tray_left_down_tick <= GetDoubleClickTime();
            pending_tray_from_left = true;
            pending_tray_click_tick = recent_down ? tray_left_down_tick : now;
            pending_tray_click_point = recent_down ? tray_left_down_point : tray_click_point(point, dpi);
            tray_menu(point);
            break;
        }
        case WM_CONTEXTMENU:
            show_combo_focus = point.x == -1 && point.y == -1;
            pending_tray_from_left = false;
            tray_menu(point);
            break;
        case WM_LBUTTONDBLCLK:
            show_combo_focus = false;
            mark_ignore_tray_left_up();
            pending_tray_from_left = false;
            pending_tray_menu.reset();
            open();
            break;
        case NIN_KEYSELECT:
            // 如果菜单还在等待读回，打开主界面后就不再弹出菜单。
            show_combo_focus = true;
            pending_tray_from_left = false;
            pending_tray_menu.reset();
            open();
            break;
        }
        return 0;
    }
    case WM_CLOSE: close_window(); return 0;
    case WM_QUERYENDSESSION: return writing ? FALSE : TRUE;
    case WM_DESTROY:
        KillTimer(hwnd, profile_timer);
        if (device_notice) UnregisterDeviceNotification(device_notice);
        remove_tray();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message_id, w, l);
}

/**
 * 进程互斥量保证每个会话只有一个图形实例，就绪事件覆盖同时启动时窗口尚未创建的间隙。
 * 手动启动的第二实例只发送打开请求，登录启动的第二实例直接退出。
 * 后台启动延后 HID 读取，直到用户打开窗口、打开托盘菜单或悬停查看电量。
 */
int run_editor(HINSTANCE instance, EditorBackend& backend, bool startup) {
    const auto open_message = RegisterWindowMessageW(open_message_name);
    const auto taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (!open_message || !taskbar_created) return 1;
    Handle ready{CreateEventW(nullptr, TRUE, FALSE, ready_name)};
    Handle mutex{CreateMutexW(nullptr, TRUE, instance_name)};
    const auto existing = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!ready.value || !mutex.value) return 1;
    if (existing) {
        // 同时启动时等待第一个窗口就绪；若原进程在初始化时退出，接管互斥量。
        const HANDLE objects[]{mutex.value, ready.value};
        const auto event = WaitForMultipleObjects(2, objects, FALSE, 5000);
        if (event == WAIT_OBJECT_0 + 1) {
            if (startup) return 0;
            const HWND window = FindWindowW(window_class, nullptr);
            if (!window) return 1;
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            AllowSetForegroundWindow(pid);
            return PostMessageW(window, open_message, 0, 0) ? 0 : 1;
        }
        if (event != WAIT_OBJECT_0 && event != WAIT_ABANDONED_0) return 1;
    }
    ResetEvent(ready.value);
    // 主界面只输入数字，避免窗口焦点触发第三方输入法及其后台组件。
    ImmDisableIME(GetCurrentThreadId());
    INITCOMMONCONTROLSEX commons{sizeof(commons), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&commons);
    Window app(instance, backend);
    app.evidence_path = backend.evidence_location();
    app.close_action = backend.close_preference();
    app.open_message = open_message;
    app.taskbar_created = taskbar_created;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpfnWndProc = window_proc;
    wc.lpszClassName = window_class;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm = reinterpret_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (!RegisterClassExW(&wc)) return 1;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const auto dpi = system_dpi();
    RECT size{0, 0, MulDiv(1032, static_cast<int>(dpi), 96), MulDiv(744, static_cast<int>(dpi), 96)};
    adjust_window_rect(size, dpi);
    const auto width = std::min(size.right - size.left, work.right - work.left);
    const auto height = std::min(size.bottom - size.top, work.bottom - work.top);
    auto hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, window_class, L"LG Hub Lite", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                work.left + (work.right - work.left - width) / 2,
                                work.top + (work.bottom - work.top - height) / 2, width, height,
                                nullptr, nullptr, instance, &app);
    if (!hwnd) return 1;
    if (startup) app.minimize();
    else {
        ShowWindow(hwnd, SW_SHOW);
        app.add_tray();
        app.read();
        app.check_update(false);
    }
    SetEvent(ready.value);
    MSG msg{};
    BOOL next = FALSE;
    while ((next = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        // Tab 显示的系统焦点提示可能一直保留；鼠标点击（含标题栏）时及时切回隐藏状态。
        const bool keyboard = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN;
        const bool pointer = msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN ||
                             msg.message == WM_MBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN ||
                             msg.message == WM_NCRBUTTONDOWN || msg.message == WM_NCMBUTTONDOWN;
        if ((keyboard || pointer) && app.show_combo_focus != keyboard) {
            app.show_combo_focus = keyboard;
            if (const auto focused = GetFocus()) InvalidateRect(focused, nullptr, FALSE);
        }
        const bool tab_key = msg.message == WM_KEYDOWN && msg.wParam == VK_TAB;
        const auto prior_focus = tab_key ? GetFocus() : nullptr;
        if (app.hidden || !IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else if (tab_key && prior_focus != GetFocus()) {
            app.reveal_focus(GetFocus());
        }
    }
    ResetEvent(ready.value);
    return next < 0 ? 1 : static_cast<int>(msg.wParam);
}
}
