#include "guide_window.hpp"
#include "guide_strings.hpp"
#include <algorithm>
#include <bit>

namespace lgh {
namespace {
constexpr UINT guide_ready = WM_APP + 32, guide_finished = WM_APP + 33;
constexpr int first_button = 101;
constexpr DWORD guide_style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;

template<class Function> Function user32_api(const char* name) {
    return std::bit_cast<Function>(GetProcAddress(GetModuleHandleW(L"user32.dll"), name));
}

/** 独立 CLI 未必总有清单（例如测试宿主），创建窗口前主动声明 Per-Monitor V2 DPI 感知。 */
void enable_dpi_awareness() {
    static const auto set_ctx = user32_api<BOOL(WINAPI*)(HANDLE)>("SetProcessDpiAwarenessContext");
    if (set_ctx) {
        if (set_ctx(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) return; // PER_MONITOR_AWARE_V2
        if (set_ctx(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-3)))) return; // PER_MONITOR_AWARE
    }
    static const auto set_aware = user32_api<BOOL(WINAPI*)()>("SetProcessDPIAware");
    if (set_aware) set_aware();
}

UINT window_dpi(HWND hwnd) {
    static const auto get_win_dpi = user32_api<UINT(WINAPI*)(HWND)>("GetDpiForWindow");
    if (hwnd && get_win_dpi) {
        if (const auto value = get_win_dpi(hwnd)) return value;
    }
    static const auto get_sys_dpi = user32_api<UINT(WINAPI*)()>("GetDpiForSystem");
    if (get_sys_dpi) {
        if (const auto value = get_sys_dpi()) return value;
    }
    const auto dc = GetDC(nullptr);
    if (!dc) return 96;
    const auto value = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return value > 0 ? static_cast<UINT>(value) : 96;
}

void adjust_rect_for_dpi(RECT& rect, DWORD style, UINT dpi) {
    static const auto adjust = user32_api<BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT)>("AdjustWindowRectExForDpi");
    if (!adjust || !adjust(&rect, style, FALSE, 0, dpi)) AdjustWindowRectEx(&rect, style, FALSE, 0);
}

HFONT make_guide_font(int pixel_height, int weight) {
    return CreateFontW(-pixel_height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    require(length > 0, "Invalid guide text");
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), length);
    result.pop_back();
    return result;
}
}

GuideFrame::GuideFrame(const wchar_t* name, const wchar_t* title, WNDPROC proc, void* context,
                       const std::array<const wchar_t*, 4>& captions, int width, int height)
    : client_width(width), client_height(height), class_name(name) {
    enable_dpi_awareness();
    auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW klass{};
    klass.lpfnWndProc = proc; klass.hInstance = instance; klass.lpszClassName = name;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    require(RegisterClassW(&klass) != 0, "Cannot register guide window");
    window = CreateWindowExW(0, name, title, guide_style, 0, 0, 1, 1, nullptr, nullptr, instance, context);
    require(window != nullptr, "Cannot create guide window");
    dpi = window_dpi(window);
    RECT bounds{0, 0, scale(client_width), scale(client_height)};
    adjust_rect_for_dpi(bounds, guide_style, dpi);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) work = monitor.rcWork;
    const int frame_w = std::min<int>(bounds.right - bounds.left, work.right - work.left);
    const int frame_h = std::min<int>(bounds.bottom - bounds.top, work.bottom - work.top);
    SetWindowPos(window, nullptr, work.left + (work.right - work.left - frame_w) / 2,
                 work.top + (work.bottom - work.top - frame_h) / 2, frame_w, frame_h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    text = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 1, 1,
                           window, nullptr, instance, nullptr);
    for (int i = 0; i < 4; ++i) {
        if (!captions[i]) continue;
        buttons[i] = CreateWindowExW(0, L"BUTTON", captions[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(first_button + i)), instance, nullptr);
    }
    layout_default();
}
GuideFrame::~GuideFrame() {
    if (IsWindow(window)) DestroyWindow(window);
    if (font) DeleteObject(font);
    UnregisterClassW(class_name, GetModuleHandleW(nullptr));
}
void GuideFrame::layout_default() {
    const auto next_font = make_guide_font(scale(16), FW_NORMAL);
    if (next_font) {
        SendMessageW(text, WM_SETFONT, reinterpret_cast<WPARAM>(next_font), FALSE);
        for (auto button : buttons)
            if (button) SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(next_font), FALSE);
        if (font) DeleteObject(font);
        font = next_font;
    }
    MoveWindow(text, scale(22), scale(20), scale(client_width - 44), scale(client_height - 104), FALSE);
    for (int i = 0; i < 4; ++i) {
        if (!buttons[i]) continue;
        MoveWindow(buttons[i], scale(22 + i * 204), scale(client_height - 68), scale(194), scale(42), FALSE);
    }
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
void GuideFrame::handle_dpi_changed(WPARAM w, LPARAM l) {
    if (const auto next = LOWORD(w)) dpi = next;
    if (l) {
        const auto& rect = *reinterpret_cast<const RECT*>(l);
        SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    layout_default();
}
void GuideFrame::dispatch(MSG& message) const {
    if (!IsDialogMessageW(window, &message)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

ButtonGuideWindow::ButtonGuideWindow(UiLocale locale)
    : tr(locale), frame_(L"LGHubLiteButtonGuide", tr(guide::buttonGuide), procedure, this,
             {tr(guide::start), tr(guide::skip), nullptr, tr(guide::finish)}, 640, 286) {
    palette_ = gui::apply_window_theme(frame_.window);
    heading_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                               0, 0, 1, 1, frame_.window, nullptr, GetModuleHandleW(nullptr), nullptr);
    for (auto button : frame_.buttons) {
        if (!button) continue;
        SendMessageW(button, BM_SETSTYLE, BS_OWNERDRAW, FALSE);
    }
    apply_scale();
    styled_ = true;
    worker_ = std::jthread([this] {
        for (;;) {
            HidDevice* device = nullptr;
            const ButtonInfo* info = nullptr;
            std::promise<std::optional<unsigned>> promise;
            {
                std::unique_lock lock(worker_state_.mutex);
                worker_state_.cv.wait(lock, [&] { return worker_state_.stop || worker_state_.has_job; });
                if (worker_state_.stop && !worker_state_.has_job) return;
                device = worker_state_.device;
                info = worker_state_.info;
                promise = std::move(worker_state_.promise);
                worker_state_.has_job = false;
            }
            try {
                auto bit = device->observe_button(*info, 30, [&] { SendMessageW(frame_.window, guide_ready, 0, 0); }, cancelled_);
                promise.set_value(bit);
            } catch (...) {
                promise.set_exception(std::current_exception());
            }
            PostMessageW(frame_.window, guide_finished, 0, 0);
        }
    });
    ShowWindow(frame_.window, SW_SHOW);
    SetForegroundWindow(frame_.window);
}
ButtonGuideWindow::~ButtonGuideWindow() {
    cancelled_ = true;
    {
        std::lock_guard lock(worker_state_.mutex);
        worker_state_.stop = true;
    }
    worker_state_.cv.notify_one();
    if (worker_.joinable()) worker_.join();
    DestroyWindow(frame_.window);
    frame_.window = nullptr;
    if (heading_font_) DeleteObject(heading_font_);
}
void ButtonGuideWindow::apply_scale() {
    const auto body_font = make_guide_font(frame_.scale(16), FW_NORMAL);
    const auto title_font = make_guide_font(frame_.scale(20), FW_SEMIBOLD);
    if (body_font) {
        SendMessageW(frame_.text, WM_SETFONT, reinterpret_cast<WPARAM>(body_font), FALSE);
        for (auto button : frame_.buttons)
            if (button) SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(body_font), FALSE);
        if (frame_.font) DeleteObject(frame_.font);
        frame_.font = body_font;
    }
    if (title_font) {
        SendMessageW(heading_, WM_SETFONT, reinterpret_cast<WPARAM>(title_font), FALSE);
        if (heading_font_) DeleteObject(heading_font_);
        heading_font_ = title_font;
    }
    RECT client{};
    GetClientRect(frame_.window, &client);
    const int width = std::max(frame_.scale(frame_.client_width), static_cast<int>(client.right - client.left));
    const int pad = frame_.scale(16), inner_x = frame_.scale(36), inner_w = width - 2 * inner_x;
    const int btn_y = frame_.scale(230), btn_h = frame_.scale(38), btn_w = frame_.scale(112);
    MoveWindow(heading_, inner_x, frame_.scale(30), inner_w, frame_.scale(54), FALSE);
    MoveWindow(frame_.text, inner_x, frame_.scale(90), inner_w, frame_.scale(112), FALSE);
    int x = pad;
    for (auto button : frame_.buttons) {
        if (!button) continue;
        const int bx = button == frame_.buttons.back() ? width - pad - btn_w : x;
        MoveWindow(button, bx, btn_y, btn_w, btn_h, FALSE);
        x += btn_w + frame_.scale(10);
    }
    RedrawWindow(frame_.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
void ButtonGuideWindow::draw_button(const DRAWITEMSTRUCT& item) const {
    const auto& p = palette_;
    const bool disabled = item.itemState & ODS_DISABLED, pressed = item.itemState & ODS_SELECTED;
    const bool focused = item.itemState & ODS_FOCUS, hot = item.itemState & ODS_HOTLIGHT;
    const bool primary = !disabled && item.CtlID == first_button;
    const auto face = disabled ? p.bg : primary ? (pressed ? gui::mix(p.accent, p.on_accent, 17) : p.accent) :
                      pressed ? p.pressed : hot ? p.hover : p.raised;
    const auto edge = disabled ? p.disabled : primary || focused ? p.accent : p.border;
    gui::fill(item.hDC, item.rcItem, p.bg);
    gui::relief(item.hDC, item.rcItem, frame_.scale(6), face, edge, p, pressed);
    auto rect = item.rcItem;
    if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
        const int inset = frame_.scale(4);
        InflateRect(&rect, -inset, -inset);
        DrawFocusRect(item.hDC, &rect);
    }
    wchar_t label[32]{};
    GetWindowTextW(item.hwndItem, label, 32);
    auto old = SelectObject(item.hDC, frame_.font);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, disabled ? p.disabled : primary ? p.on_accent : p.text);
    DrawTextW(item.hDC, label, -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    SelectObject(item.hDC, old);
}
LRESULT CALLBACK ButtonGuideWindow::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<ButtonGuideWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<ButtonGuideWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, w, l);
    if (self->styled_) {
        switch (message) {
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window, &area);
            const auto dc = reinterpret_cast<HDC>(w);
            const int pad = self->frame_.scale(16);
            gui::fill(dc, area, self->palette_.bg);
            gui::rounded(dc, {pad, pad, area.right - pad, self->frame_.scale(214)},
                         self->frame_.scale(12), self->palette_.panel, self->palette_.divider);
            return TRUE;
        }
        case WM_CTLCOLORSTATIC: {
            auto dc = reinterpret_cast<HDC>(w);
            SetBkColor(dc, self->palette_.panel);
            SetDCBrushColor(dc, self->palette_.panel);
            SetTextColor(dc, reinterpret_cast<HWND>(l) == self->heading_ ? self->palette_.text : self->palette_.secondary);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM: self->draw_button(*reinterpret_cast<const DRAWITEMSTRUCT*>(l)); return TRUE;
        case WM_DPICHANGED: {
            if (const auto next = LOWORD(w)) self->frame_.dpi = next;
            if (l) {
                const auto& rect = *reinterpret_cast<const RECT*>(l);
                SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            self->apply_scale();
            return 0;
        }
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
            self->palette_ = gui::apply_window_theme(window);
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            break;
        }
    }
    switch (message) {
    case WM_CLOSE:
        self->choice_ = Choice::finish;
        self->cancelled_ = true;
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && self->listening_) self->cancelled_ = true;
        break;
    case WM_COMMAND:
        if (self->listening_) return 0;
        switch (LOWORD(w)) {
        case IDOK: {
            auto focused = GetFocus();
            if (focused && GetParent(focused) == window && IsWindowEnabled(focused))
                SendMessageW(focused, BM_CLICK, 0, 0);
            break;
        }
        case first_button: self->choice_ = Choice::start; break;
        case first_button + 1: self->choice_ = Choice::skip; break;
        case first_button + 3: case IDCANCEL: self->choice_ = Choice::finish; break;
        }
        return 0;
    case guide_ready:
        if (GetForegroundWindow() != window) self->cancelled_ = true;
        if (!self->cancelled_) {
            SetWindowTextW(self->frame_.text, self->tr(guide::pressNow));
            UpdateWindow(self->frame_.text);
        }
        return 0;
    case WM_APPCOMMAND: return TRUE;
    }
    return DefWindowProcW(window, message, w, l);
}
bool ButtonGuideWindow::pump() {
    MSG message{};
    if (GetMessageW(&message, nullptr, 0, 0) <= 0) {
        choice_ = Choice::finish;
        cancelled_ = true;
        return false;
    }
    frame_.dispatch(message);
    return true;
}
std::string ButtonGuideWindow::choose(const std::string& step, const std::string& status) {
    if (choice_ == Choice::finish) return "2";
    choice_ = Choice::waiting;
    cancelled_ = false;
    SetWindowTextW(heading_, wide(step).c_str());
    const auto body = tr(guide::startHint) + wide(status);
    SetWindowTextW(frame_.text, body.c_str());
    for (auto button : frame_.buttons) if (button) EnableWindow(button, TRUE);
    SetFocus(frame_.buttons.front());
    while (choice_ == Choice::waiting && pump()) {}
    return choice_ == Choice::start ? "" : choice_ == Choice::skip ? "1" : "2";
}
std::optional<unsigned> ButtonGuideWindow::observe(HidDevice& device, const ButtonInfo& info) {
    if (GetForegroundWindow() != frame_.window) throw Error(Errc::cancelled, "Guide is not in the foreground");
    listening_ = true;
    for (auto button : frame_.buttons) if (button) EnableWindow(button, FALSE);
    SetWindowTextW(frame_.text, tr(guide::preparing));
    // HID 接收可等待 30 秒；界面线程继续处理关闭和失焦，持久工作线程完成报告后再通知唤醒。
    std::future<std::optional<unsigned>> result;
    {
        std::lock_guard lock(worker_state_.mutex);
        worker_state_.device = &device;
        worker_state_.info = &info;
        worker_state_.promise = std::promise<std::optional<unsigned>>{};
        result = worker_state_.promise.get_future();
        worker_state_.has_job = true;
    }
    worker_state_.cv.notify_one();
    while (result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        if (!pump()) {
            // 收到退出消息时仍需泵出 SendMessage(guide_ready)，防止工作线程在结束前死锁。
            while (result.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                    if (msg.message != WM_QUIT) frame_.dispatch(msg);
            }
            break;
        }
    }
    listening_ = false;
    auto bit = result.get();
    if (cancelled_ || GetForegroundWindow() != frame_.window) throw Error(Errc::cancelled, "Observation cancelled");
    return bit;
}
void ButtonGuideWindow::finish(const std::string& status) {
    if (choice_ == Choice::finish) return;
    choice_ = Choice::waiting;
    SetWindowTextW(heading_, tr(guide::finished));
    SetWindowTextW(frame_.text, wide(status).c_str());
    EnableWindow(frame_.buttons[0], FALSE);
    EnableWindow(frame_.buttons[1], FALSE);
    EnableWindow(frame_.buttons[3], TRUE);
    SetFocus(frame_.buttons[3]);
    while (choice_ == Choice::waiting && pump()) {}
}
}
