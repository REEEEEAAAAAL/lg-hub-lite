#pragma once
#include "gui_backend.hpp"
#include "physical_layout.hpp"
#include "window_theme.hpp"
#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <future>
#include <thread>
#include <uxtheme.h>
#include <variant>

namespace lgh::gui {
inline constexpr auto window_class = L"LGHubLite.Editor.Window";
inline constexpr auto instance_name = L"Local\\LGHubLite.Editor.Instance";
inline constexpr auto ready_name = L"Local\\LGHubLite.Editor.Ready";
inline constexpr auto open_message_name = L"LGHubLite.Editor.Open";
inline constexpr UINT work_done = WM_APP + 1, tray_event = WM_APP + 2, update_done = WM_APP + 3;
inline constexpr UINT_PTR profile_timer = 1;

enum Id {
    device_id = 100, profile_id, evidence_id, reload_id, save_id, restore_id, discard_id,
    dpi_tab, mapping_tab, rate_tab, default_id, shift_id, activate_id, slot_id, action_id,
    top_view_id, side_view_id, settings_id, settings_back_id, close_action_id, startup_id,
    check_update_id, repository_id, release_id, auto_update_id, language_id,
    dpi_value_first = 130, dpi_enable_first = 140, diagram_first = 150, modifier_first = 170, rate_first = 190
};
enum class Page { dpi, mapping, rate };
enum class MouseView { top, side };
// clean 是针对干净草稿的完成提示，发生下一次编辑时由未保存提示替代。
enum class Tone { normal, ok, warning, clean, preview_mismatch };
enum class ButtonRole { normal, primary, danger };
struct Failure { std::wstring message; std::optional<Errc> code; };
struct ReadOutcome { Scan scan; std::optional<Evidence> evidence; UiMessage evidence_note; };
struct ImportedEvidence { Evidence evidence; std::filesystem::path path; bool remembered; };
struct DpiPreview {
    std::uint16_t value;
    std::optional<std::uint8_t> slot; // 空档位表示恢复预览前的运行 DPI。
};
struct DpiReadback { std::optional<std::uint16_t> value; };
struct ProfileRead {
    std::size_t index;
    std::optional<Snapshot> snapshot;
    bool battery_checked = false;
    std::optional<BatteryStatus> battery{};
};
struct RuntimeSelection {
    Snapshot snapshot;
    bool follow_active_profile;
};
/** 托盘自绘菜单项的测量与绘制上下文，生命周期由宿主窗口的菜单生命周期托管。 */
struct TrayMenuItem {
    std::wstring text;
    int max_text_width = 0;
    int padding = 0;
    int width_bias = 0;
    bool has_submenu = false;
};
using Outcome = std::variant<std::monostate, ReadOutcome, ImportedEvidence, SaveResult, DpiReadback,
                             ProfileRead, RuntimeSelection, Failure>;

/**
 * UI 线程拥有窗口、当前快照和草稿。单个工作线程只处理操作请求，结束后通过消息交还结果。
 * base 是草稿基准，devices 是最近读回的候选列表。两者分开保存，避免读取结果覆盖未提交的修改。
 */
struct Window {
    HWND hwnd = nullptr;
    HINSTANCE instance;
    EditorBackend& backend;
    UiLocale tr;
    UINT dpi = 96, open_message = 0, taskbar_created = 0;
    HDEVNOTIFY device_notice = nullptr;
    bool hidden = false, has_tray = false, modal = false;
    std::wstring published_tray_tip;
    ULONGLONG next_battery_check = 0;
    bool close_pending = false, close_after_save = false, refresh_pending = false;
    bool busy = false, writing = false, fresh = false, conflicting = false;
    bool checking_profile = false, checking_battery = false;
    CloseAction close_action = CloseAction::ask;
    bool showing_settings = false;
    std::optional<bool> startup_enabled;
    UiMessage settings_error;
    UpdateSettings updates;
    ReleaseResult (*lookup_release)();
    std::future<ReleaseResult> pending_update;
    UiMessage update_message;
    bool update_available = false;
    unsigned connection_epoch = 0, job_epoch = 0;
    std::thread worker;
    Outcome outcome;
    std::vector<ConnectedDevice> devices;
    std::optional<std::size_t> selected;
    std::optional<ConnectedDevice> base;
    std::optional<Evidence> evidence;
    std::filesystem::path evidence_path;
    UiMessage evidence_note;
    bool importing_evidence = false;
    UiMessage evidence_import_error;
    std::vector<std::pair<Bytes, Bytes>> confirmed_unlisted_writes;
    std::function<int(std::wstring_view, std::wstring_view)> confirm_override;
    std::optional<std::uint16_t> damaged;
    std::uint16_t sector = 0;
    std::optional<EditorDraft> draft;
    std::array<std::wstring, 5> dpi_text;
    std::array<bool, 5> dpi_valid{true, true, true, true, true};
    unsigned slot = 0;
    Page page = Page::dpi;
    MouseView mouse_view = MouseView::top;
    UiMessage status;
    Tone tone = Tone::normal;
    bool status_warning = false;

    using Palette = gui::Palette;
    Palette color{};
    std::array<HWND, 220> controls{};
    HWND title{}, summary{}, battery{}, battery_icon{}, device_label{}, profile_label{},
         message{}, page_title{}, page_hint{}, dpi_track{}, mouse_body{},
         mapping_current{}, mapping_preview{}, rate_current{}, modifier_label{}, close_label{}, language_label{}, settings_notice{},
         evidence_label{}, evidence_help{}, evidence_status{}, evidence_directory{}, version_label{}, update_status{};
    std::array<HWND, 5> dpi_labels{}, dpi_states{}, dpi_fields{};
    std::vector<HWND> fonts;
    std::vector<std::pair<HWND, UiText>> localized_controls;
    HFONT normal_font{}, small_font{}, title_font{}, heading_font{}, strong_font{};
    HWND hovered{};
    bool show_combo_focus = false;
    int scroll_x = 0, scroll_y = 0, wheel_delta = 0;
    bool updating_scrollbars = false;
    HBRUSH bg_brush{}, panel_brush{}, dpi_panel_brush{}, field_brush{};
    DiagramKind photo_kind = DiagramKind::none, layout_kind = DiagramKind::none;
    MouseView layout_mouse_view = MouseView::top;
    std::array<HBITMAP, 2> photos{};
    void release_photos();
    std::vector<std::uint16_t> profiles;
    std::vector<std::uint8_t> dpi_slots;
    std::vector<Action> actions;
    std::vector<unsigned> rates;
    unsigned marker = 0;
    int dpi_axis_y = 0; // 标尺子窗口内的像素坐标，绘制和命中检测共用。
    int dragging = -1;
    int drag_offset = 0, drag_origin = 0;
    std::optional<DpiPreview> queued_preview, preview_job, live_preview;
    bool unverified_preview = false;
    bool preview_changed_externally = false;
    std::optional<std::uint16_t> profile_change_target;
    std::optional<POINT> pending_tray_menu;
    bool in_tray_menu = false;
    bool tray_menu_from_left_click = false;
    bool pending_tray_from_left = false;
    bool tray_double_clicked = false;
    bool ignore_tray_left_up = false;
    POINT tray_left_down_point{};
    POINT pending_tray_click_point{};
    POINT tray_left_click_point{};
    ULONGLONG tray_left_down_tick = 0;
    ULONGLONG pending_tray_click_tick = 0;
    ULONGLONG tray_left_click_tick = 0;
    ULONGLONG ignore_tray_left_up_until = 0;
    mutable std::deque<TrayMenuItem> tray_items;
    mutable HFONT tray_font = nullptr, tray_bold_font = nullptr;
    mutable HTHEME tray_theme = nullptr;
    mutable int tray_item_height = 0;
    mutable UINT tray_dpi = 0;
    std::function<void()> after_preview;
    bool preview_blocked = false;
    bool rendering = false;

    explicit Window(HINSTANCE module, EditorBackend& source, ReleaseResult (*lookup)() = check_github_release)
        : instance(module), backend(source), tr{source.language_preference()}, updates(source.update_settings()), lookup_release(lookup),
          update_available(newer_release(updates.latest_tag)) {}
    ~Window();
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    void create_view();
    void set_fonts();
    void apply_language();
    void theme();
    void layout_view();
    void paint_background(HDC) const;
    void update_scrollbars();
    void scroll_view(int bar, unsigned request);
    void reveal_focus(HWND child);
    void render();
    void render_status();
    void paint_marker_track(HWND, HDC);
    void paint_battery(HWND, HDC) const;
    /** 保留原生按钮消息，为主窗口和模态框共用悬停反馈。 */
    void style_button(HWND button);
    /** 使用所属面板的配色。palette 必须在复选框销毁前保持有效。 */
    void style_checkbox(HWND checkbox, const Palette& palette);
    void paint_mouse(HWND, HDC);
    void hit_mouse(HWND, POINT);
    HBITMAP mouse_photo();
    void draw_item(const DRAWITEMSTRUCT&, const Palette&, ButtonRole role = ButtonRole::normal) const;
    void input(int id, int notification);
    bool can_edit_dpi() const;
    std::optional<unsigned> applied_dpi_slot() const;
    /** 选中并试用档位。原生 EDIT 的输入保留原样，避免重置光标和选区。 */
    void select_dpi(unsigned index, std::uint16_t value, bool update_text = true);
    void select_mapping(unsigned index);
    COLORREF dpi_tint(unsigned index) const;
    COLORREF dpi_card_surface(unsigned index) const;
    COLORREF dpi_card_border(unsigned index) const;
    bool shows_dpi_page() const { return !showing_settings && page == Page::dpi; }
    void run_preview(DpiPreview);
    /** 等待运行配置核对并结束预览，再继续会改变草稿或设备会话的操作。返回是否已延后。 */
    bool stop_preview(std::function<void()> next);
    int scale(int logical) const { return MulDiv(logical, static_cast<int>(dpi), 96); }
    static constexpr int control_height = 36, min_client_width = 680, min_client_height = 604;
    HWND control(int id) const { return controls.at(static_cast<std::size_t>(id)); }

    void start(std::function<Outcome()> job, bool write = false);
    void read();
    /** 使用当前端点核对生效配置。完整读取仍由重新读取和窗口恢复负责。 */
    void check_profile(bool include_battery = false);
    void accept_result();
    /** 处理工作线程占用设备时排队的退出、托盘菜单和重新读取。 */
    void finish_pending(bool allow_close, bool refresh_menu);
    void choose_evidence();
    /** 手动检查绕过每日限频，与已有检查合并，独立于鼠标读写线程。 */
    void check_update(bool manual);
    void finish_update();
    void save(bool exit = false);
    void restore();
    bool confirm_unlisted_write();
    void discard();
    void adopt(std::optional<std::size_t> index, std::uint16_t preferred_sector = 0);
    void set_profile(std::uint16_t target);
    std::optional<std::uint16_t> unused_profile() const;
    void change_profile(bool add);
    void close_window();
    void request_close();
    bool abandon(std::wstring_view reason, bool offer_save = false);
    void status_text(UiMessage text, Tone style = Tone::normal);
    void connection_changed();
    bool dirty() const;
    bool matches_latest() const;
    bool evidence_matches() const;
    std::wstring access_issue() const;
    std::wstring validation_issue() const;
    bool add_tray();
    std::wstring tray_tip() const;
    void update_tray_tip();
    void remove_tray();
    /** 保留草稿并恢复预览前的 DPI。仅托盘模式需要先确认通知区入口可用。 */
    void minimize(bool keep_taskbar = false);
    void open();
    HMENU create_tray_menu(std::optional<POINT> anchor = {}) const;
    void clear_tray_menu() const;
    void measure_tray_item(MEASUREITEMSTRUCT&) const;
    void draw_tray_item(const DRAWITEMSTRUCT&) const;
    void tray_menu(POINT point, bool refresh = true);
    bool handle_tray_menu_message(const MSG& msg);
    bool near_tray_click(POINT point) const;
    void mark_ignore_tray_left_up();
    bool consume_ignore_tray_left_up();
    void switch_runtime(std::uint16_t target, std::optional<std::uint8_t> dpi_slot);
    int ask(std::wstring_view title, std::wstring_view description,
            const std::vector<std::pair<int, const wchar_t*>>& choices, int default_id,
            int primary_id = IDYES, int danger_id = 0);
};
}
