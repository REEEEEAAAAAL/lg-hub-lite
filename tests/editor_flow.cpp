#include "../src/gui.hpp"
#include "../src/guide_window.hpp"
#include <cstring>
#include <cmath>
#include <commctrl.h>
#include <dwmapi.h>
#include <fstream>
#include <iostream>

using namespace lgh;
using namespace lgh::gui;

namespace {
void check(bool passed, const char* message) { if (!passed) throw std::runtime_error(message); }

/** 原生窗口、菜单和键盘消息都留在测试桌面，避免抢占当前桌面的焦点或接收用户输入。 */
struct TestDesktop {
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    HDESK isolated = CreateDesktopW((L"LGHubLiteTest-" + std::to_wstring(GetCurrentProcessId())).c_str(),
                                    nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    ~TestDesktop() {
        if (!isolated) return;
        SetThreadDesktop(original);
        CloseDesktop(isolated);
    }
};

Snapshot sample() {
    Snapshot s;
    s.identity = {"G502 X LIGHTSPEED", {1, 2, 3, 4}, {0x40, 0x9f, 0xc0, 0x98, 0, 0}, Bytes(16, 0x12)};
    s.mode = 1;
    s.active_sector = 1;
    s.dpi_index = 3;
    s.current_dpi = 3500;
    s.rate_ms = 1;
    s.caps = {{1, 3, 1, 2, 2, 11, 16, 0, 255, 10, 4, 0, 0, 0, 0, 0}, {100, 25600}, 50, 0x8b};
    auto& directory = s.sectors[0] = Bytes(255, 0xff);
    directory[0] = 0;
    directory[1] = directory[2] = 1;
    directory[4] = 0;
    directory[5] = 2;
    directory[6] = 1;
    seal(directory);
    auto& profile = s.sectors[1] = Bytes(255);
    profile[0] = 1;
    profile[1] = 3;
    constexpr std::array<std::uint16_t, 5> dpi{800, 1500, 2000, 3500, 5000};
    for (std::size_t i = 0; i < dpi.size(); ++i) {
        profile[3 + 2 * i] = static_cast<std::uint8_t>(dpi[i]);
        profile[4 + 2 * i] = static_cast<std::uint8_t>(dpi[i] >> 8);
    }
    profile[32] = 0x80;
    profile[33] = profile[35] = 1;
    seal(profile);
    auto& other = s.sectors[2] = profile;
    other[1] = 1;
    other[5] = 0x40;
    other[6] = 0x06;
    seal(other);
    return s;
}

Evidence proof(const Snapshot& s) {
    const auto links = link_support(s.identity);
    auto first = s, second = s;
    first.connection = links == LinkSupport::receiver_only ? Connection::wireless : Connection::wired;
    second.connection = links == LinkSupport::wired_only ? Connection::wired : Connection::wireless;
    return {first, second, {0, 1}, {{ActionKind::disabled}}, true};
}
ConnectedDevice target(const Snapshot& s) {
    return {{L"test-path", 0x046d, 0xc547, 0xff00, 2, 20, 20, L"fixture"}, 1, s};
}
struct Backend final : EditorBackend {
    Snapshot saved = sample();
    std::uint16_t sensor = saved.current_dpi;
    std::vector<std::uint16_t> previews;
    std::optional<WriteRequest> last_write;
    std::optional<SaveState> write_failure;
    std::optional<std::uint16_t> lose_preview_reply;
    std::optional<std::uint16_t> restore_expected;
    std::optional<Errc> profile_failure;
    bool fail_next_restore = false;
    bool fail_settings_write = false;
    unsigned profile_reads = 0, full_reads = 0, battery_reads = 0;
    std::optional<BatteryStatus> charge;
    Language saved_language = Language::chinese;
    Language language_preference() override { return saved_language; }
    bool remember_language(Language value) override {
        if (fail_settings_write) return false;
        saved_language = value;
        return true;
    }
    CloseAction saved_close = CloseAction::ask;
    std::optional<bool> saved_startup = false;
    UpdateSettings saved_updates{false, 0, {}};
    UpdateSettings update_settings() override { return saved_updates; }
    bool set_automatic_updates(bool enabled) override {
        if (fail_settings_write) return false;
        saved_updates.automatic = enabled;
        return true;
    }
    void remember_update_attempt(std::int64_t timestamp) override { saved_updates.last_attempt = timestamp; }
    void remember_release(const std::wstring& tag) override { saved_updates.latest_tag = tag; }
    Scan scan() override {
        ++full_reads;
        auto current = saved;
        current.current_dpi = sensor;
        auto device = target(current);
        device.battery = charge;
        return {{device}, false, {}};
    }
    std::optional<Snapshot> read_profile_change(const ConnectedDevice& previous, std::optional<BatteryStatus>* battery) override {
        ++profile_reads;
        if (profile_failure) throw Error(*profile_failure, "Profile check failed");
        if (battery) { ++battery_reads; *battery = charge; }
        if (saved.mode == previous.snapshot.mode && saved.active_sector == previous.snapshot.active_sector &&
            saved.dpi_index == previous.snapshot.dpi_index) return {};
        auto current = previous.snapshot;
        current.mode = saved.mode;
        current.active_sector = saved.active_sector;
        current.dpi_index = saved.dpi_index;
        current.rate_ms = saved.rate_ms;
        current.current_dpi = sensor;
        return current;
    }
    /** 模拟固件启用板载配置及其默认档位。 */
    void press_profile_button(std::uint8_t next) {
        saved.active_sector = next;
        const auto settings = profile_settings(saved, next);
        saved.dpi_index = settings.dpi.default_index;
        sensor = settings.dpi.values.at(saved.dpi_index);
    }
    SaveResult write(const WriteRequest& request) override {
        last_write = request;
        if (write_failure) return {*write_failure, "Injected failure", "test.lghbackup"};
        saved = request.base.snapshot;
        check(sensor == saved.current_dpi, "Saving should end the runtime preview first");
        saved.sectors.at(request.patch.sector) = apply_patch(saved, request.patch);
        const auto settings = profile_settings(saved, request.patch.sector);
        saved.dpi_index = request.active_dpi.value_or(settings.dpi.default_index);
        sensor = saved.current_dpi = settings.dpi.values[saved.dpi_index];
        return {SaveState::success, "verified", "test.lghbackup", saved};
    }
    std::optional<std::uint16_t> preview_dpi(const ConnectedDevice&, std::optional<std::uint16_t> expected,
                                             std::uint16_t value, bool restoring) override {
        check(restoring || sensor == expected, "Preview did not carry forward the actual DPI");
        previews.push_back(value);
        if (restoring) restore_expected = expected;
        if (restoring && fail_next_restore) {
            fail_next_restore = false;
            throw Error(Errc::disconnected, "Cannot restore until reconnect");
        }
        if (restoring && expected && sensor != expected && sensor != value) return {};
        sensor = value >= 13000 ? static_cast<std::uint16_t>(value + 25) : value;
        if (value == lose_preview_reply) throw Error(Errc::timeout, "Lost the device reply");
        return sensor;
    }
    Snapshot switch_runtime(const ConnectedDevice& base, const Evidence&, std::uint16_t sector,
                            std::optional<std::uint8_t> slot, bool) override {
        check(sensor == base.snapshot.current_dpi, "Tray command should stop preview first");
        const auto settings = profile_settings(saved, sector);
        saved.active_sector = static_cast<std::uint8_t>(sector);
        saved.dpi_index = slot.value_or(settings.dpi.default_index);
        sensor = saved.current_dpi = settings.dpi.values.at(saved.dpi_index);
        return saved;
    }
    SaveResult change_profile(const ConnectedDevice&, const Evidence&, std::uint16_t, std::optional<std::uint16_t>) override {
        throw std::runtime_error("Unexpected directory write");
    }
    Evidence load_evidence(const std::filesystem::path&) override { return proof(sample()); }
    std::filesystem::path evidence_location() override { return {}; }
    bool remember_evidence(const std::filesystem::path&) override { return true; }
    CloseAction close_preference() override { return saved_close; }
    bool remember_close(CloseAction action) override {
        if (fail_settings_write) return false;
        saved_close = action;
        return true;
    }
    std::optional<bool> startup_enabled() override { return saved_startup; }
    bool set_startup(bool enabled) override {
        if (fail_settings_write) return false;
        saved_startup = enabled;
        return true;
    }
    bool writes_enabled() const override { return true; }
};

/** 同步模拟工作线程完成消息，使用与正式窗口相同的结果处理；不需要 HID 或交互桌面。 */
void complete(Window& app, Outcome outcome, bool write = false) {
    app.busy = true;
    app.writing = write;
    app.worker = std::thread([&app, result = std::move(outcome)]() mutable { app.outcome = std::move(result); });
    app.accept_result();
}
void read(Window& app, Snapshot snapshot, bool conflict = false) {
    complete(app, ReadOutcome{Scan{{target(snapshot)}, conflict, {}}, proof(sample()), {}});
}

/** 全部实物图和插画都须以预乘透明竖图嵌入 EXE。检查资源能由正式绘制路径使用的 Win32 API 加载。 */
void check_photos() {
    for (int id = 201; id <= 218; ++id) {
        const auto photo = static_cast<HBITMAP>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id),
                                                          IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
        BITMAP bitmap{};
        const auto loaded = photo && GetObjectW(photo, sizeof(bitmap), &bitmap) == sizeof(bitmap);
        check(loaded && bitmap.bmWidth > 0 && bitmap.bmHeight > bitmap.bmWidth && bitmap.bmBitsPixel == 32 &&
              bitmap.bmBits, "A vertical mouse diagram is missing or has the wrong bitmap format");
        bool clear = false, edge = false, opaque = false;
        const auto* pixels = static_cast<const RGBQUAD*>(bitmap.bmBits);
        for (long i = 0; i < bitmap.bmWidth * bitmap.bmHeight; ++i) {
            const auto& px = pixels[i];
            const auto alpha = px.rgbReserved;
            check(std::max({px.rgbBlue, px.rgbGreen, px.rgbRed}) <= alpha, "Bitmap has straight-alpha pixels");
            clear |= alpha == 0;
            opaque |= alpha == 255;
            edge |= alpha > 0 && alpha < 255;
        }
        DeleteObject(photo);
        check(clear && edge && opaque, "Diagram must include transparent margins and antialiased edges");
    }
}

/** 同一占位 ID 可能来自不同鼠标。重扫时不得借此从首选设备跳回身份不明的端点。 */
void check_unverified_device_selection() {
    for (auto id : {Bytes(4, 0), Bytes(4, 0xff), Bytes{}}) {
        Backend backend;
        Window app(nullptr, backend);
        auto unknown = sample();
        unknown.identity.unit_id = id;
        read(app, unknown);
        check(app.base && !app.draft, "A placeholder ID should permit inspection only");
        complete(app, ReadOutcome{Scan{{target(backend.saved), target(unknown)}, false, {}}, {}, {}});
        check(app.selected == 0 && app.base->snapshot.identity == backend.saved.identity,
              "Identical placeholder IDs were treated as a verified device match");
    }
}

/** 目录未发布和副本已写入可以同时成立，保留备份提示并阻止直接重新提交。 */
void check_unpublished_copy() {
    Backend backend;
    Window app(nullptr, backend);
    read(app, backend.saved);
    app.profile_change_target = 3;
    complete(app, SaveResult{SaveState::failed, "Disabled profile copied", "copy.lghbackup", {}, true}, true);
    check(!app.fresh && !app.access_issue().empty() && app.tone == Tone::warning &&
          app.status.chinese.find(L"停用") != std::wstring::npos &&
          app.status.english.find(L"disabled") != std::wstring::npos &&
          app.status.english.find(L"copy.lghbackup") != std::wstring::npos,
          "A failed clone hid the persisted copy or the backup path");
}

/** 放弃草稿触发的重读应显示外部调整，后续显式读取再清除提示。 */
void check_discard_external_change() {
    Backend backend;
    Window app(nullptr, backend);
    read(app, backend.saved);
    app.select_dpi(1, 1700);
    app.accept_result();
    backend.sensor = 2200;
    app.discard();
    while (app.worker.joinable()) app.accept_result();
    check(!app.dirty() && app.matches_latest() && app.base->snapshot.current_dpi == 2200 &&
          app.tone == Tone::warning && app.status.chinese.find(L"外部") != std::wstring::npos &&
          app.status.english.find(L"external") != std::wstring::npos && !backend.last_write,
          "Discard silently replaced the external change warning with a normal read status");
    app.read();
    app.accept_result();
    check(app.tone == Tone::clean, "The external change notice persisted after an explicit reload");
}

/** 从第四档点选第二档并拖动，确认只保留最新预览，保存仍激活第二档。 */
void check_dpi_preview() {
    Backend backend;
    Window app(nullptr, backend);
    const auto original = sample();
    read(app, original);
    check(app.applied_dpi_slot() == 3 && app.marker == 3, "Initial active DPI slot");
    app.select_dpi(1, 1500);
    app.accept_result();
    check(app.marker == 1 && app.applied_dpi_slot() == 1 && backend.sensor == 1500,
          "Selecting a marker should preview its saved value");
    app.select_dpi(1, 1750, true);
    app.select_dpi(1, 1850, true);
    app.accept_result();
    app.accept_result();
    check(backend.previews == std::vector<std::uint16_t>{1500, 1750, 1850} && backend.sensor == 1850 &&
          app.applied_dpi_slot() == 1 && !backend.last_write && app.base->snapshot == original,
          "Preview should use the latest DPI without saving the profile");
    app.save();
    app.accept_result();
    app.accept_result();
    check(backend.last_write && backend.last_write->active_dpi == 1 && backend.sensor == 1850 &&
          app.base->snapshot.dpi_index == 1 && app.draft->dpi.default_index == 3 && !app.dirty(),
          "Saving the second slot should make it active while preserving the fourth-slot default");

    app.select_dpi(0, 950, true);
    app.discard();
    app.accept_result();
    app.accept_result();
    check(backend.sensor == 1850 && app.marker == 1 && app.draft->dpi.values[0] == 800 && !app.dirty(),
          "Discard during a preview should restore the last saved runtime DPI");

    app.select_dpi(0, 13000);
    app.accept_result();
    check(app.applied_dpi_slot() == 0 && app.live_preview->value == 13025 && app.draft->dpi.values[0] == 13000,
          "Preview should show the verified sensor value and retain the requested draft value");
    app.select_dpi(0, 13500);
    app.accept_result();
    app.discard();
    app.accept_result();
    check(backend.sensor == 1850 && !app.dirty(), "Discard should restore after a differing DPI readback");
}

/** 预览命令已执行但未收到读回，且第一次恢复断连。两种按钮顺序都应恢复原值。 */
void check_dpi_recovery(bool reload_first) {
    Backend backend;
    Window app(nullptr, backend);
    app.evidence_path = L"fixture";
    read(app, sample());
    backend.lose_preview_reply = 13000;
    app.select_dpi(0, 13000);
    app.accept_result();
    check(backend.sensor == 13025 && !app.applied_dpi_slot() && app.unverified_preview,
          "Unverified preview should retain a recovery baseline");
    backend.fail_next_restore = true;
    auto reload = [&] { app.read(); while (app.worker.joinable()) app.accept_result(); };
    auto discard = [&] { app.discard(); while (app.worker.joinable()) app.accept_result(); };
    if (reload_first) reload();
    else discard();
    check(app.unverified_preview && app.base->snapshot.current_dpi == 3500 && app.dirty(),
          "Failed restoration should retain the original DPI and allow a retry");
    if (reload_first) { discard(); reload(); }
    else { reload(); discard(); }
    check(backend.sensor == 3500 && app.applied_dpi_slot() == 3 && !app.dirty() && app.matches_latest(),
          "Reload and discard should recover a preview that applied a different value");
}

/** 第二次预览丢回复与已读回后恢复断线的处理不同。重连时只后者有可信的预期值。 */
void check_preview_retry_baseline() {
    for (bool lost_reply : {false, true}) {
        Backend backend;
        Window app(nullptr, backend);
        app.evidence_path = L"fixture";
        read(app, backend.saved);
        app.select_dpi(0, 900);
        app.accept_result();
        if (lost_reply) backend.lose_preview_reply = 13000;
        app.select_dpi(1, 13000);
        app.accept_result();
        backend.fail_next_restore = true;
        app.discard();
        app.refresh_pending = app.close_pending = true;
        app.accept_result();
        check(!app.refresh_pending && !app.close_pending && !app.worker.joinable() && backend.previews.size() == 3,
              "A queued refresh or exit survived a failed restore");
        const auto expected = lost_reply ? std::nullopt : std::optional<std::uint16_t>(13025);
        check(app.unverified_preview && backend.restore_expected == expected && app.dirty(),
              "Recovery used an obsolete sensor value after a later preview lost its reply");
        if (!lost_reply) backend.sensor = 2200; // 重连后其他应用修改了当前档位的运行 DPI。
        app.discard();
        while (app.worker.joinable()) app.accept_result();
        check(backend.restore_expected == expected && backend.sensor == (lost_reply ? 3500 : 2200) &&
              app.base->snapshot.current_dpi == backend.sensor && !app.dirty() && !app.unverified_preview &&
              !app.live_preview && !backend.last_write,
              "Retrying a confirmed preview restoration overwrote an external DPI change");
    }
}

/** 在窗口恢复的两种时序下走同一托盘切换和重读路径，同时覆盖单独切档与未保存草稿。 */
void check_tray_profile_selection(bool reopen_while_switching) {
    Backend backend;
    Window app(nullptr, backend);
    app.has_tray = true;
    app.evidence_path = L"fixture";
    read(app, backend.saved);
    auto finish = [&] { while (app.worker.joinable()) app.accept_result(); };

    app.minimize();
    app.switch_runtime(2, {});
    if (!reopen_while_switching) finish();
    app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
    finish();
    check(!app.hidden && app.matches_latest() && app.sector == 2 && !app.dirty() &&
          app.dpi_text[1] == L"1600" && app.applied_dpi_slot() == 1,
          "Reopening after a tray profile switch should show the new active profile and its default DPI");

    app.set_profile(1);
    app.switch_runtime(2, 0);
    finish();
    check(app.sector == 1 && app.matches_latest() && backend.saved.active_sector == 2 && backend.sensor == 800,
          "Tray DPI selection should preserve the profile being edited");

    app.set_profile(2);
    app.draft->rate_hz = 500;
    app.minimize();
    app.switch_runtime(1, {});
    app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
    finish();
    check(app.sector == 2 && app.matches_latest() && app.dirty() && app.draft->rate_hz == 500 &&
          backend.saved.active_sector == 1 && !backend.last_write,
          "Tray profile selection should keep unsaved edits attached to the original profile");
}

/** 保存结果返回前从托盘重新打开窗口，自动刷新不能盖掉故障提示或直接开放重试。 */
void check_failed_save_on_reopen() {
    for (auto state : {SaveState::failed, SaveState::uncertain, SaveState::persisted_activation_failed}) {
        Backend backend;
        backend.write_failure = state;
        Window app(nullptr, backend);
        app.has_tray = true;
        app.evidence_path = L"fixture";
        read(app, backend.saved);
        // 只切换档位时没有扇区写入，激活失败不能声称已经写入。
        if (state == SaveState::persisted_activation_failed) app.draft->active_dpi = 1;
        else app.draft->rate_hz = 500;
        app.save();
        app.minimize();
        app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
        app.accept_result();
        check(!app.worker.joinable() && backend.last_write && app.dirty() && !app.matches_latest() &&
              app.tone == Tone::warning && app.status.chinese.find(L"test.lghbackup") != std::wstring::npos &&
              app.status.english.find(L"test.lghbackup") != std::wstring::npos,
              "Reopening the editor swallowed an unverified write result and its backup location");
        if (state == SaveState::persisted_activation_failed)
            check(app.status.chinese.find(L"已写入") == std::wstring::npos &&
                  app.status.english.find(L"written") == std::wstring::npos,
                  "Activation-only failure claimed that a profile had been written");
        app.save();
        check(!app.worker.joinable(), "A failed save was retried without reloading");
        app.read();
        app.accept_result();
        check(app.matches_latest() && app.dirty() && !app.worker.joinable(),
              "Explicit reload did not recover an unchanged profile and draft");
    }
}

/** 后台首次悬停才发现设备，已有设备仅在缓存过期后读取一次电量，不影响草稿或运行 DPI。 */
void check_tray_battery() {
    Backend backend;
    backend.charge = BatteryStatus{62, false};
    Window app(nullptr, backend);
    app.hidden = true;
    const auto hover = [&] {
        app.dispatch(tray_event, 0, WM_MOUSEMOVE);
        while (app.worker.joinable()) app.accept_result();
    };
    hover();
    check(backend.full_reads == 1 && app.tray_tip() == L"当前电量：62%", "Cold tray battery read failed");
    app.draft->rate_hz = 500;
    hover();
    check(backend.battery_reads == 0 && backend.full_reads == 1, "A repeated hover should reuse the battery cache");
    backend.charge = BatteryStatus{0, true};
    app.next_battery_check = 0;
    hover();
    check(backend.battery_reads == 1 && app.tray_tip().ends_with(L"当前电量：0%（充电中）") &&
          app.dirty() && backend.previews.empty() && !backend.last_write, "Battery refresh changed the draft or missed a real zero");
    backend.charge.reset();
    app.next_battery_check = 0;
    hover();
    check(app.tray_tip().ends_with(L"当前电量：暂无读数"), "An unavailable reading reused an old percentage");
    app.devices.at(*app.selected).battery = BatteryStatus{90, false};
    app.connection_changed();
    check(app.tray_tip().ends_with(L"当前电量：暂无读数"), "Disconnect should invalidate the hidden tray tooltip");
}

/** 模拟鼠标自行切换板载槽位，再从托盘恢复窗口。 */
void check_mouse_profile_on_reopen() {
    Backend backend;
    Window app(nullptr, backend);
    app.has_tray = true;
    read(app, backend.saved);
    app.minimize();
    backend.press_profile_button(2);
    app.dispatch(tray_event, 0, WM_LBUTTONUP);
    app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
    app.dispatch(tray_event, 0, WM_LBUTTONUP);
    while (app.worker.joinable()) app.accept_result();
    check(!app.hidden && backend.full_reads == 1 && backend.profile_reads == 1 && !app.pending_tray_menu,
          "A tray double-click received during the profile check should cancel the menu and reopen the editor once");
    check(app.selected && app.devices.at(*app.selected).snapshot.active_sector == 2,
          "Reopening should read the profile activated by the mouse");
    check(app.sector == 2 && app.dpi_text[1] == L"1600" && app.applied_dpi_slot() == 1,
          "Reopening after a mouse profile switch should edit the newly active profile");
}

/** 走可见窗口的计时器和隐藏窗口的托盘回调，并检查菜单实际使用的读数。 */
void check_mouse_profile_sync(UINT click) {
    Backend backend;
    Window app(nullptr, backend);
    app.has_tray = true;
    read(app, backend.saved);
    auto finish = [&] { while (app.worker.joinable()) app.accept_result(); };

    backend.press_profile_button(2);
    app.dispatch(WM_TIMER, profile_timer, 0);
    finish();
    check(app.matches_latest() && app.sector == 2 && app.dpi_text[1] == L"1600" && app.applied_dpi_slot() == 1,
          "The visible editor should automatically follow a physical profile switch");

    app.set_profile(1);
    app.dispatch(WM_TIMER, profile_timer, 0);
    finish();
    check(app.sector == 1 && app.matches_latest(), "An unchanged runtime profile should preserve the editor selection");

    app.set_profile(2);
    app.draft->rate_hz = 500;
    app.minimize();
    backend.press_profile_button(1);
    backend.charge = BatteryStatus{76, false};
    const auto reads = backend.profile_reads;
    app.dispatch(WM_TIMER, profile_timer, 0);
    check(!app.worker.joinable(), "The hidden editor should defer reading until a tray interaction");
    app.dispatch(tray_event, 0, click);
    check(app.pending_tray_menu && app.worker.joinable(),
          "A tray click should start opening the menu immediately, without a click timer");
    finish();
    check(backend.profile_reads == reads + 1 && backend.battery_reads == 1 &&
          backend.full_reads == 0 && !app.pending_tray_menu && app.fresh && app.selected &&
          app.devices.at(*app.selected).snapshot.active_sector == 1 && app.sector == 2 &&
          app.draft->rate_hz == 500 && app.dirty() && !app.matches_latest(),
          "The tray menu should refresh runtime data without a full scan and keep the old draft guarded");

    const auto menu = app.create_tray_menu();
    check(menu != nullptr, "Cannot build the tray menu");
    wchar_t battery[64]{}, label[64]{};
    GetMenuStringW(menu, 1, battery, static_cast<int>(std::size(battery)), MF_BYPOSITION);
    GetMenuStringW(menu, 3, label, static_cast<int>(std::size(label)), MF_BYPOSITION);
    const auto battery_style = GetMenuState(menu, 1, MF_BYPOSITION);
    const auto profiles = GetSubMenu(menu, 7);
    const bool checked = (GetMenuState(menu, 5, MF_BYPOSITION) & MF_CHECKED) != 0 &&
        profiles && (GetMenuState(profiles, 0, MF_BYPOSITION) & MF_CHECKED) != 0 &&
        (GetMenuState(profiles, 1, MF_BYPOSITION) & MF_CHECKED) == 0;
    DestroyMenu(menu);
    check((battery_style & (MF_GRAYED | MF_DISABLED | MF_CHECKED)) == 0 &&
          std::wstring_view(battery) == L"当前电量：76%",
          "The refreshed battery reading should use an active non-checked style directly below Open");
    check(checked && std::wstring_view(label).ends_with(L"1500"),
          "The tray menu should show the new active profile, its DPI values and the checked slot");
    app.discard();
    check(app.sector == 1 && app.matches_latest() && !app.dirty(),
          "Discarding the old draft should load the current active profile");
}

/** 定时核对与用户输入和隐藏窗口重叠时，保留草稿并避免恢复到旧配置的 DPI。 */
void check_profile_sync_during_preview() {
    Backend backend;
    Window app(nullptr, backend);
    app.has_tray = true;
    read(app, backend.saved);
    auto finish = [&] { while (app.worker.joinable()) app.accept_result(); };

    app.dispatch(WM_TIMER, profile_timer, 0);
    app.select_dpi(0, 850, true);
    finish();
    check(backend.previews == std::vector<std::uint16_t>{850} && app.dpi_text[0] == L"850" &&
          app.draft->dpi.values[0] == 850 && app.dirty(),
          "Editing DPI during a profile check should retain the edit and run the preview");

    backend.press_profile_button(2);
    app.dispatch(WM_TIMER, profile_timer, 0);
    app.minimize();
    finish();
    check(app.hidden && !app.live_preview && !app.after_preview && app.sector == 1 && app.dirty() &&
          !app.matches_latest() && backend.sensor == 1600 && backend.previews.size() == 1,
          "Hiding after an external profile switch should leave the new profile DPI intact");
}

/** 在定时同步和托盘取电量的间隙，身份冲突必须使旧端点失效，失败的核对不能放行等候中的写入。 */
void check_failed_profile_check() {
    for (bool battery : {false, true}) {
        for (auto failure : {Errc::conflict, Errc::protocol, Errc::unsupported, Errc::disconnected, Errc::timeout}) {
            Backend idle;
            idle.profile_failure = failure;
            Window viewer(nullptr, idle);
            read(viewer, idle.saved);
            viewer.check_profile(battery);
            viewer.accept_result();
            check(viewer.matches_latest() == (failure == Errc::timeout || failure == Errc::disconnected),
                  "Only a transient idle check may retry on the same endpoint");
            for (bool save : {false, true}) {
                Backend backend;
                backend.profile_failure = failure;
                Window app(nullptr, backend);
                app.evidence_path = L"fixture";
                read(app, backend.saved);
                app.devices.at(*app.selected).battery = BatteryStatus{52, false};
                app.check_profile(battery);
                if (save) {
                    app.draft->rate_hz = 500;
                    app.save();
                } else app.select_dpi(1, 1650);
                app.accept_result();
                check(!app.worker.joinable() && !app.matches_latest() && !app.access_issue().empty() &&
                      app.dirty() && app.tone == Tone::warning && !backend.last_write && backend.previews.empty(),
                      "A failed runtime check released an unverified preview or save");
                check(app.tray_tip().ends_with(L"当前电量：暂无读数"), "A failed check retained the old battery reading");
                app.read();
                app.accept_result();
                check(app.matches_latest() && (save ? app.draft->rate_hz == 500 : app.draft->dpi.values[1] == 1650) &&
                      !app.worker.joinable() && !backend.last_write && backend.previews.empty(),
                      "Reload should retain the draft without resubmitting the failed operation");
            }
        }
    }
}

/** 直接试用和等候轮询后试用都需要首次确认。取消后连续输入只改草稿，不再弹窗或发送。 */
void check_unlisted_preview(const Snapshot& mouse) {
    for (bool polling : {false, true}) {
        for (int answer : {IDCANCEL, IDYES}) {
            Backend backend;
            backend.saved = mouse;
            Window app(nullptr, backend);
            complete(app, ReadOutcome{Scan{{target(mouse)}, false, {}}, proof(mouse), {}});
            unsigned prompts = 0;
            app.confirm_override = [&](std::wstring_view, std::wstring_view) { ++prompts; return answer; };
            if (polling) app.check_profile();
            app.select_dpi(1, 1650);
            while (app.worker.joinable()) app.accept_result();
            app.select_dpi(1, 1700);
            while (app.worker.joinable()) app.accept_result();
            check(prompts == 1 && app.dirty() && app.draft->dpi.values[1] == 1700 && !backend.last_write,
                  "Live preview on an unlisted mouse must request first-write confirmation once");
            if (answer == IDCANCEL)
                check(backend.previews.empty() && app.confirmed_unlisted_writes.empty(),
                      "Canceling the first preview changed an unlisted mouse");
            else
                check(backend.previews == std::vector<std::uint16_t>{1650, 1700} && backend.sensor == 1700,
                      "Confirmed previews did not reach the selected unlisted mouse");
            app.discard();
            while (app.worker.joinable()) app.accept_result();
            check(prompts == 1 && backend.sensor == mouse.current_dpi && !app.dirty(),
                  "Discarding an unlisted preview should restore the original DPI without a new prompt");
        }
    }
}

LRESULT CALLBACK forward_editor_commands(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    switch (message) {
    case WM_COMMAND:
    case update_done:
    case WM_CLOSE:
    case WM_MEASUREITEM:
    case WM_DRAWITEM:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_SIZE:
    case WM_DPICHANGED:
    case WM_HSCROLL:
    case WM_VSCROLL:
        return reinterpret_cast<Window*>(context)->dispatch(message, w, l);
    }
    return DefSubclassProc(hwnd, message, w, l);
}

/** 以原生子窗口的命中和通知验证输入框、标尺、按键标注的入口，无需向系统注入输入。 */
void check_native_controls() {
    Backend backend;
    const auto instance = GetModuleHandleW(nullptr);
    Window app(instance, backend, [] { return ReleaseResult{L"v1000.0.0", {}}; });
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    app.hwnd = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 1048, 763,
                               nullptr, nullptr, instance, nullptr);
    check(app.hwnd != nullptr, "Cannot create fixture window");
    struct FixtureWindow { HWND handle; ~FixtureWindow() { DestroyWindow(handle); } } fixture{app.hwnd};
    SetWindowSubclass(app.hwnd, forward_editor_commands, 1, reinterpret_cast<DWORD_PTR>(&app));
    app.theme();
    app.create_view();
    const auto shown = [](HWND child) { return (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0; };
    const auto bounds = [](HWND child) {
        RECT rect{};
        GetWindowRect(child, &rect);
        return rect;
    };
    const auto caption = [](HWND child) {
        const int length = GetWindowTextLengthW(child);
        std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
        text.resize(static_cast<std::size_t>(GetWindowTextW(child, text.data(), length + 1)));
        return text;
    };
    const auto selector = app.control(device_id);
    const auto evidence_button = app.control(evidence_id);
    app.render();
    check(shown(selector) && !IsWindowEnabled(selector) && !shown(evidence_button),
          "The editor should show the empty device selector and hide the evidence picker");
    read(app, sample());
    check(shown(selector) && IsWindowEnabled(selector) && SendMessageW(selector, CB_GETCOUNT, 0, 0) == 1,
          "A single device should still be selectable from the dropdown");
    const auto hit_center = [&](HWND child) {
        RECT rect{};
        GetClientRect(child, &rect);
        POINT center{rect.right / 2, rect.bottom / 2};
        MapWindowPoints(child, app.hwnd, &center, 1);
        return ChildWindowFromPointEx(app.hwnd, center, CWP_SKIPINVISIBLE);
    };
    const auto edit = app.control(dpi_value_first + 1);
    check(hit_center(edit) == edit, "DPI input background intercepted a digit click");
    RECT track_box{}, label_box{};
    GetWindowRect(app.dpi_track, &track_box);
    GetWindowRect(app.dpi_labels[1], &label_box);
    const auto check_track_spacing = [&] {
        RECT chart{}, label{};
        GetWindowRect(app.dpi_track, &chart);
        GetWindowRect(app.dpi_labels[1], &label);
        const auto outside = (label.top - app.scale(6)) - chart.bottom;
        const auto inside = chart.bottom - chart.top - app.dpi_axis_y - app.scale(27);
        check(outside >= app.scale(8) && outside <= app.scale(22) && std::abs(inside - outside) <= 2,
              "DPI ruler padding should balance the space above the stage cards at every window size");
    };
    check_track_spacing();
    const auto check_dpi_grouping = [&] {
        for (unsigned i = 0; i < app.dpi_fields.size(); ++i) {
            const auto field = bounds(app.dpi_fields[i]), name = bounds(app.dpi_labels[i]), state = bounds(app.dpi_states[i]);
            const auto toggle = bounds(app.control(dpi_enable_first + static_cast<int>(i)));
            check(name.left == field.left && name.right == field.right &&
                  state.left == toggle.left && state.right == toggle.right &&
                  (GetWindowLongPtrW(app.dpi_labels[i], GWL_STYLE) & SS_TYPEMASK) == SS_CENTER &&
                  (GetWindowLongPtrW(app.dpi_states[i], GWL_STYLE) & SS_TYPEMASK) == SS_CENTER &&
                  name.top == state.top && name.bottom <= field.top &&
                  field.top - name.bottom <= app.scale(6) &&
                  std::abs((app.scale(6) - 1) - (field.top - name.bottom)) <= 2 &&
                  field.top == toggle.top && field.bottom == toggle.bottom &&
                  std::abs(toggle.left - field.right - app.scale(2)) <= 1,
                  "Stage name and status should center vertically between the card border and input");
            if (i + 1 < app.dpi_fields.size())
                check(bounds(app.dpi_fields[i + 1]).left - toggle.right >= app.scale(20),
                      "The gaps between DPI groups should be wider than the gap inside a group");
        }
    };
    check_dpi_grouping();
    const auto toggle = app.control(dpi_enable_first + 1);
    const auto dpi_input = app.control(dpi_value_first + 1);
    check(hit_center(toggle) == toggle && GetNextDlgTabItem(app.hwnd, dpi_input, FALSE) == toggle &&
          caption(toggle) == L"启用第 2 档" && SendMessageW(toggle, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "The DPI switch should follow its input in tab order and expose its native checked state");
    const auto press_space = [](HWND child) {
        SendMessageW(child, WM_KEYDOWN, VK_SPACE, 0);
        SendMessageW(child, WM_KEYUP, VK_SPACE, 0);
    };
    press_space(toggle);
    check(!IsWindowEnabled(dpi_input) && !app.draft->dpi.values[1] &&
          SendMessageW(toggle, BM_GETCHECK, 0, 0) == BST_UNCHECKED && caption(app.dpi_states[1]) == L"已禁用",
          "Space should disable the DPI slot and synchronize its native control state");
    press_space(toggle);
    check(IsWindowEnabled(dpi_input) && app.draft->dpi.values[1] == 1500 &&
          SendMessageW(toggle, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "Space should re-enable the DPI slot at its prior value");
    const auto applied_toggle = app.control(dpi_enable_first + 3);
    press_space(applied_toggle);
    check(app.draft->dpi.values[3] == 3500 && SendMessageW(applied_toggle, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "A referenced DPI slot must stay enabled and checked after a rejected toggle");
    app.status_text(L"已读取设备配置。", Tone::clean);
    const auto dc = GetDC(edit);
    SendMessageW(app.hwnd, WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(edit));
    const auto input_tint = GetTextColor(dc);
    SendMessageW(app.hwnd, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(app.dpi_labels[1]));
    const auto label_tint = GetTextColor(dc);
    const auto label_face = GetBkColor(dc);
    SendMessageW(app.hwnd, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(app.dpi_states[1]));
    const auto state_face = GetBkColor(dc);
    SendMessageW(app.hwnd, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(app.dpi_labels[3]));
    const auto active_face = GetBkColor(dc);
    ReleaseDC(edit, dc);
    check(input_tint == app.dpi_tint(1) && label_tint == input_tint, "DPI field and label differ from the track color");
    check(label_face == app.color.dpi_card && state_face == label_face &&
          (app.color.high_contrast || (label_face != app.color.dpi_panel && label_face != app.color.field)),
          "DPI labels should share a card surface distinct from the panel and input in the default theme");
    check(active_face == app.dpi_card_surface(3) &&
          (app.color.high_contrast || (active_face != app.color.dpi_card && app.dpi_card_border(3) != app.color.divider)),
          "The applied DPI stage card should stand out from inactive stages");
    const auto click_edit = [&](unsigned position, unsigned expected) {
        const auto point = SendMessageW(edit, EM_POSFROMCHAR, position, 0);
        SendMessageW(edit, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(edit, WM_LBUTTONUP, 0, point);
        DWORD first = 0, last = 0;
        SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&first), reinterpret_cast<LPARAM>(&last));
        check(first == expected && last == expected, "Native DPI input lost the requested caret position");
    };
    click_edit(1, 4);
    while (app.worker.joinable()) app.accept_result();
    check(app.applied_dpi_slot() == 1 && backend.sensor == 1500, "Clicking the DPI input did not preview");
    check(app.color.high_contrast ||
          (app.dpi_card_surface(1) != app.color.dpi_card && app.dpi_card_surface(3) == app.color.dpi_card),
          "Previewing another DPI slot should move the active card highlight");
    click_edit(3, 3);
    SendMessageW(edit, EM_SETSEL, 1, 2);
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"8"));
    while (app.worker.joinable()) app.accept_result();
    check(backend.sensor == 1800 && app.draft->dpi.values[1] == 1800 &&
          SendMessageW(edit, EM_GETSEL, 0, 0) == MAKELRESULT(2, 2),
          "Editing a digit did not preview or preserve the caret");

    RECT track{};
    GetClientRect(app.dpi_track, &track);
    const auto x = static_cast<int>(std::lround(36 + (track.right - 72) * 0.66 * (2000 - 100) / (4000 - 100)));
    const auto point = MAKELPARAM(x, track.bottom - (label_box.top - track_box.bottom) - app.scale(27));
    SendMessageW(app.dpi_track, WM_LBUTTONDOWN, MK_LBUTTON, point);
    SendMessageW(app.dpi_track, WM_LBUTTONUP, 0, point);
    while (app.worker.joinable()) app.accept_result();
    check(app.applied_dpi_slot() == 2 && backend.sensor == 2000, "Clicking a marker without dragging did not preview");
    const auto marker_edit = app.control(dpi_value_first + 2);
    check(SendMessageW(marker_edit, EM_GETSEL, 0, 0) == MAKELRESULT(4, 4),
          "Selecting a DPI marker should leave the caret after the last digit");

    app.switch_runtime(1, 4);
    while (app.worker.joinable()) app.accept_result();
    check(backend.sensor == 5000 && app.applied_dpi_slot() == 4 && app.draft->dpi.values[1] == 1800 && app.dirty(),
          "Tray DPI selection should end preview and preserve unrelated edits");

    SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
    const auto callout = app.control(diagram_first + 1);
    check(hit_center(callout) == callout, "Mouse canvas intercepted the mapping callout");
    SendMessageW(callout, BM_CLICK, 0, 0);
    check(app.slot == 1 && SendMessageW(app.control(action_id), CB_GETDROPPEDSTATE, 0, 0),
          "Clicking the callout did not open the binding selector");

    SendMessageW(app.control(action_id), CB_SHOWDROPDOWN, FALSE, 0);
    SendMessageW(app.control(dpi_tab), BM_CLICK, 0, 0);
    RECT outer{}, client{};
    GetWindowRect(app.hwnd, &outer);
    GetClientRect(app.hwnd, &client);
    const auto frame_width = outer.right - outer.left - client.right;
    const auto frame_height = outer.bottom - outer.top - client.bottom;
    const auto resize = [&](int width, int height, UINT dpi) {
        RECT target{0, 0, MulDiv(width, static_cast<int>(dpi), 96) + frame_width,
                    MulDiv(height, static_cast<int>(dpi), 96) + frame_height};
        SendMessageW(app.hwnd, WM_DPICHANGED, MAKELONG(dpi, dpi), reinterpret_cast<LPARAM>(&target));
    };
    const auto scrollbars = [&] { return GetWindowLongPtrW(app.hwnd, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL); };
    const auto fully_visible = [&](HWND child) {
        RECT box{}, viewport{};
        GetWindowRect(child, &box);
        MapWindowPoints(HWND_DESKTOP, app.hwnd, reinterpret_cast<POINT*>(&box), 2);
        GetClientRect(app.hwnd, &viewport);
        return box.left >= 0 && box.top >= 0 && box.right <= viewport.right && box.bottom <= viewport.bottom;
    };

    // 高缩放下工作区可能小于窗口的逻辑最小尺寸，键盘应仍可到达底部保存按钮。
    resize(630, 490, 120);
    check(scrollbars() == (WS_HSCROLL | WS_VSCROLL), "Small work area did not expose both scrollbars");
    const auto save = app.control(save_id);
    check(!fully_visible(save), "The fixture did not place Save outside the viewport");
    app.reveal_focus(save);
    check(fully_visible(save) && app.scroll_x > 0 && app.scroll_y > 0, "Save cannot be reached by keyboard");
    SendMessageW(app.hwnd, WM_VSCROLL, SB_TOP, 0);
    SendMessageW(app.hwnd, WM_HSCROLL, SB_LEFT, 0);
    check(!app.scroll_x && !app.scroll_y && fully_visible(app.control(device_id)), "Scrolling did not return to the device selector");
    resize(Window::min_client_width, Window::min_client_height, 144);
    check_track_spacing();
    check_dpi_grouping();
    check(!scrollbars() && fully_visible(save), "The compact layout still scrolls or clips Save at its minimum size");
    const auto check_toolbar = [&] {
        const auto device = bounds(selector), profile = bounds(app.control(profile_id)), activate = bounds(app.control(activate_id));
        const auto width = activate.right - device.left;
        check(device.top == profile.top && profile.top == activate.top &&
              profile.left - device.right >= app.scale(7) && activate.left - profile.right >= app.scale(7) &&
              device.right - device.left < width * 56 / 100 && profile.right - profile.left >= app.scale(150) &&
              activate.right - activate.left >= app.scale(136) && !shown(evidence_button),
              "The editor toolbar should have room for all three daily controls");
    };
    check_toolbar();

    const auto before = bounds(app.dpi_track);
    resize(Window::min_client_width, 920, 144);
    check_track_spacing();
    check_dpi_grouping();
    const auto after = bounds(app.dpi_track);
    const auto options = bounds(app.control(default_id));
    const auto footer = bounds(app.message);
    const auto reload = bounds(app.control(reload_id));
    check(after.bottom - after.top > before.bottom - before.top + app.scale(160) &&
          reload.top - options.bottom < app.scale(100), "The DPI panel did not use the added vertical space");
    check(footer.left == reload.left && std::abs(reload.top - footer.bottom - app.scale(6)) <= 1,
          "The operation status should sit directly above Reload");
    app.status_text(L"状态待核实。\r\n请重新读取设备。", Tone::warning);
    const auto expanded_footer = bounds(app.message);
    check(expanded_footer.top < footer.top && expanded_footer.bottom == footer.bottom,
          "The status region should expand upwards only when the message wraps");
    SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
    check(bounds(app.control(top_view_id)).top > bounds(app.mouse_body).bottom,
          "The diagram view switch should be below the mouse");
    resize(1260, 920, 144);
    check_toolbar();
    const auto diagram = bounds(app.mouse_body);
    const auto binding = bounds(app.control(slot_id));
    const auto mapping_panel = bounds(app.page_title);
    check(diagram.top - mapping_panel.bottom > app.scale(100) && binding.top >= diagram.top &&
          std::abs((diagram.left + binding.right) - (mapping_panel.left + mapping_panel.right)) <= app.scale(1),
          "The diagram and form should be centered together on a large window");
    SendMessageW(app.control(rate_tab), BM_CLICK, 0, 0);
    check(!shown(app.mouse_body) && !shown(app.control(action_id)) && shown(app.control(rate_first)),
          "Mapping controls stayed visible when switching to report rates");
    const auto first_rate = bounds(app.control(rate_first));
    const auto last_rate = bounds(app.control(rate_first + static_cast<int>(app.rates.size()) - 1));
    const auto panel = bounds(app.page_title);
    check(first_rate.left > panel.left && last_rate.right < panel.right &&
          std::abs((first_rate.left + last_rate.right) - (panel.left + panel.right)) <= app.scale(1) &&
          first_rate.bottom - first_rate.top > app.scale(Window::control_height) &&
          first_rate.top - panel.bottom < app.scale(150),
          "Report rate choices should stay compact, centered, and near the page heading");

    app.discard();
    SendMessageW(app.control(rate_first), BM_CLICK, 0, 0);
    wchar_t draft_status[128]{};
    GetWindowTextW(app.message, draft_status, static_cast<int>(std::size(draft_status)));
    check(std::wstring_view(draft_status) == L"草稿未保存",
          "A new edit should replace the previous discard acknowledgement");
    app.discard();
    auto other = sample();
    other.connection = Connection::wired;
    other.identity.name = "G502 HERO Gaming Mouse";
    other.identity.model_id = {0xc0, 0x8b, 0, 0, 0, 0};
    other.caps.descriptor[1] = 2;
    complete(app, ReadOutcome{Scan{{target(sample()), target(other)}, false, {}}, proof(sample()), {}});
    check(shown(selector) && SendMessageW(selector, CB_GETCOUNT, 0, 0) == 2, "The selector should list both devices");
    wchar_t option[128]{};
    SendMessageW(selector, CB_GETLBTEXT, 1, reinterpret_cast<LPARAM>(option));
    check(std::wstring_view(option) == L"2. G502 HERO · USB", "Device entry should identify the model and connection");
    const auto choose_device = [&](int index) {
        SendMessageW(selector, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
        SendMessageW(app.hwnd, WM_COMMAND, MAKEWPARAM(device_id, CBN_SELCHANGE), reinterpret_cast<LPARAM>(selector));
    };
    choose_device(1);
    check(app.selected == 1 && app.base->snapshot.identity == other.identity, "The selector did not adopt the chosen mouse");
    SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
    check(shown(app.mouse_body) && shown(app.control(slot_id)), "Legacy G502 should show a diagram and its slot list");
    auto slot_entry = [&](unsigned index) {
        wchar_t buf[128]{};
        SendMessageW(app.control(slot_id), CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(buf));
        return std::wstring(buf);
    };
    check(slot_entry(0) == L"左键 · 左键点击" &&
          slot_entry(4).starts_with(L"侧面前进键 (G5) · ") &&
          slot_entry(5).starts_with(L"侧面狙击键 (DPI Shift) · ") &&
          slot_entry(9).starts_with(L"滚轮右倾 · ") &&
          slot_entry(10).starts_with(L"滚轮左倾 · "),
          "G502 HERO dropdown should map legacy 0x8100 slot order to physical keys");
    choose_device(0);

    // 校验其余未实测型号在映射页上的物理按键表与回退路径。
    struct PhysicalExpectation {
        const char* name;
        std::array<std::uint8_t, 6> model_id;
        std::uint8_t format;
        std::uint8_t button_count;
        Connection connection;
        bool expects_diagram;
        unsigned check_slot;
        const wchar_t* expected_prefix;
        const wchar_t* expected_callout;
    };
    constexpr PhysicalExpectation expectations[]{
        {"Logitech G502 X PLUS", {0x40, 0x99, 0xc0, 0x95, 0, 0}, 5, 11, Connection::wired, true, 9, L"左键旁上键 (G8) · ", L"左键旁上键"},
        {"Logitech G502 X", {0xc0, 0x99, 0, 0, 0, 0}, 4, 11, Connection::wired, true, 10, L"左键旁下键 (G7) · ", L"左键旁下键"},
        {"Logitech G502 X PLUS Millennium Falcon", {0x40, 0xb2, 0xc0, 0x9e, 0, 0}, 5, 11, Connection::wired, true, 9, L"左键旁上键 (G8) · ", L"左键旁上键"},
        {"G502 LIGHTSPEED Wireless", {0x40, 0x7f, 0xc0, 0x8d, 0, 0}, 3, 11, Connection::wired, true, 4, L"侧面前进键 (G5) · ", nullptr},
        {"G502 Proteus Core", {0xc0,0x7d,0,0,0,0}, 1, 11, Connection::wired, true, 0, L"左键 · ", nullptr},
        {"G502 Proteus Spectrum", {0xc3,0x32,0,0,0,0}, 2, 11, Connection::wired, true, 0, L"左键 · ", nullptr},
        {"PRO X SUPERLIGHT 2 chassis", {0x40,0xa9,0xc0,0x9b,0,0}, 5, 5, Connection::wired, true, 3, L"后侧键 · ", nullptr},
        {"PRO X SUPERLIGHT", {0x40, 0x93, 0xc0, 0x94, 0, 0}, 3, 5, Connection::wired, true, 4, L"前侧键 · ", nullptr},
        {"G PRO Wireless", {0x40, 0x79, 0xc0, 0x88, 0, 0}, 2, 8, Connection::wired, true, 5, L"底部 DPI 键 · ", nullptr},
        {"G703 Wireless Gaming Mouse", {0x40, 0x70, 0xc0, 0x87, 0, 0}, 2, 6, Connection::wired, true, 5, L"顶部 DPI 键 · ", nullptr},
        {"G102 LIGHTSYNC Gaming Mouse", {0xc0, 0x92, 0, 0, 0, 0}, 4, 6, Connection::wired, true, 3, L"后侧键 · ", nullptr},
        {"G305 LIGHTSPEED", {0x40, 0x74, 0, 0, 0, 0}, 3, 6, Connection::wireless, true, 5, L"顶部 DPI 键 · ", nullptr},
        {"G903 LIGHTSPEED w/ HERO", {0x40, 0x87, 0xc0, 0x91, 0, 0}, 4, 12, Connection::wired, true, 7, L"顶部 DPI- 键 · ", nullptr},
        {"G903 LIGHTSPEED w/ HERO", {0x40, 0x87, 0xc0, 0x91, 0, 0}, 4, 12, Connection::wired, true, 11, L"保留槽位 11（无实体键） · ", nullptr},
        {"G604 LIGHTSPEED", {0x40, 0x85, 0, 0, 0, 0}, 3, 16, Connection::wireless, true, 3, L"拇指键 G4（下排前） · ", nullptr},
        {"G604 LIGHTSPEED", {0x40, 0x85, 0, 0, 0, 0}, 3, 16, Connection::wireless, true, 10, L"左键旁上键 (DPI+) · ", nullptr},
        {"G604 LIGHTSPEED", {0x40, 0x85, 0, 0, 0, 0}, 3, 16, Connection::wireless, true, 13, L"保留槽位 13（无实体键） · ", nullptr},
        {"G502 HERO Custom Firmware", {0xc0, 0x8b, 0, 0, 0, 0}, 2, 9, Connection::wired, false, 0, L"槽位 0 · 左键点击", nullptr},
    };
    resize(858, 604, 96);
    for (const auto& item : expectations) {
        auto dev = sample();
        dev.identity = {item.name, {3, 4, 5, 6}, Bytes(item.model_id.begin(), item.model_id.end()), Bytes(16, 0x12)};
        dev.connection = item.connection;
        dev.caps.descriptor[1] = item.format;
        dev.caps.descriptor[5] = item.button_count;
        auto dev_proof = proof(dev);
        dev_proof.wired.connection = item.connection;
        complete(app, ReadOutcome{Scan{{target(dev)}, false, {}}, dev_proof, {}});
        SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
        check(shown(app.mouse_body) == item.expects_diagram, "Unexpected diagram visibility for model layout");
        check(slot_entry(item.check_slot).starts_with(item.expected_prefix),
              "Mapped dropdown did not display the verified physical button label");
        if (item.expected_callout) {
            check(caption(app.control(diagram_first + static_cast<int>(item.check_slot))) == item.expected_callout,
                  "G502 X family diagram callout should distinguish factory G7/G8 labels");
        }
        if (item.expects_diagram) {
            // SVG 视口中的实体键中心独立于生产热点表。实际加载的资源、坐标、控件均须对应当前模具。
            struct Probe { unsigned slot; int x, y; };
            struct Chassis { int resource, count; Probe top, side; };
            Chassis chassis{};
            switch (item.model_id[1]) {
            case 0x7d: case 0x32: case 0x7f: chassis = {203, 11, {10,62,54}, {5,24,62}}; break;
            case 0x92: chassis = {205, 6, {5,64,83}, {4,42,75}}; break;
            case 0x74: chassis = {217, 6, {5,61,78}, {4,35,78}}; break;
            case 0x70: chassis = {207, 6, {5,64,83}, {3,51,109}}; break;
            case 0x93: case 0xa9: chassis = {209, 5, {2,64,42}, {3,47,109}}; break;
            case 0x79: chassis = {211, 8, {5,112,193}, {3,47,109}}; break;
            case 0x87: chassis = {213, 11, {8,64,110}, {6,87,75}}; break;
            case 0x85: chassis = {215, 13, {12,82,54}, {8,51,123}}; break;
            }
            if (chassis.resource) {
                check(app.slot < static_cast<unsigned>(chassis.count) && shown(app.control(diagram_first + static_cast<int>(app.slot))),
                      "Changing chassis should reveal the selected physical button");
                std::array<unsigned, 13> seen{};
                for (const bool side : {false, true}) {
                    const auto view = side ? MouseView::side : MouseView::top;
                    SendMessageW(app.control(side ? side_view_id : top_view_id), BM_CLICK, 0, 0);
                    check(app.mouse_view == view, "Native view button did not switch diagram");
                    const auto ref = static_cast<HBITMAP>(LoadImageW(app.instance,
                        MAKEINTRESOURCEW(chassis.resource + int(side)), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
                    BITMAP bitmap{}, expected{};
                    check(GetObjectW(app.mouse_photo(), sizeof(bitmap), &bitmap) && GetObjectW(ref, sizeof(expected), &expected) &&
                          bitmap.bmWidth == expected.bmWidth && bitmap.bmHeight == expected.bmHeight &&
                          std::memcmp(bitmap.bmBits, expected.bmBits, static_cast<size_t>(bitmap.bmWidthBytes * bitmap.bmHeight)) == 0,
                          "Switching model or view left a stale bitmap in the editor");
                    DeleteObject(ref);
                    std::vector<RECT> labels;
                    const auto canvas = bounds(app.mouse_body);
                    for (int i = 0; i < 13; ++i) {
                        const auto button = app.control(diagram_first + i);
                        if (!shown(button)) continue;
                        ++seen.at(i);
                        const auto box = bounds(button);
                        RECT overlap{};
                        check(box.left >= canvas.left && box.right <= canvas.right && box.top >= canvas.top &&
                              box.bottom <= canvas.bottom, "Diagram label extends beyond canvas");
                        for (const auto& other_box : labels)
                            check(!IntersectRect(&overlap, &box, &other_box), "Diagram labels overlap");
                        labels.push_back(box);
                        SendMessageW(button, BM_CLICK, 0, 0);
                        check(app.slot == static_cast<unsigned>(i), "Callout selected another slot");
                        SendMessageW(app.control(action_id), CB_SHOWDROPDOWN, FALSE, 0);
                    }
                    const auto probe = side ? chassis.side : chassis.top;
                    RECT area{};
                    GetClientRect(app.mouse_body, &area);
                    const int top = MulDiv(1, area.bottom, 184), bottom = MulDiv(181, area.bottom, 184);
                    const int height = bottom - top, width = MulDiv(height, bitmap.bmWidth, bitmap.bmHeight);
                    const int center = (MulDiv(113, area.right, 400) + MulDiv(285, area.right, 400)) / 2;
                    const auto hit = [&](Probe key) {
                        const int x = center - width / 2 + MulDiv(key.x * 2, width, bitmap.bmWidth);
                        const int y = top + MulDiv(key.y, height, 220);
                        app.slot = 0;
                        SendMessageW(app.mouse_body, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
                        check(app.slot == key.slot, "Physical hotspot selected another slot");
                        SendMessageW(app.control(action_id), CB_SHOWDROPDOWN, FALSE, 0);
                    };
                    hit(probe);
                    if (chassis.resource == 211 && !side) {
                        hit({6,117,110});
                        hit({7,117,84});
                    }
                    if (chassis.resource == 215 && side) {
                        for (unsigned column = 0; column < 3; ++column) {
                            const int y = 65 + 29 * static_cast<int>(column);
                            hit({3 + column,29,y});
                            hit({6 + column,51,y});
                        }
                    }
                    // 从另一视图用下拉框重新选中同一实体键，也应自动回到它所在的视图。
                    SendMessageW(app.control(side ? top_view_id : side_view_id), BM_CLICK, 0, 0);
                    SendMessageW(app.control(slot_id), CB_SETCURSEL, probe.slot, 0);
                    app.input(slot_id, CBN_SELCHANGE);
                    check(app.mouse_view == view && app.slot == probe.slot, "Slot selector did not reveal its physical view");
                }
                for (int i = 0; i < 13; ++i)
                    check(seen.at(i) == unsigned(i < chassis.count), "Missing, duplicate or reserved diagram hot spot");
            }
        }
        if (item.button_count == 9) {
            check(caption(app.page_hint) == L"从下拉列表选择板载槽位与当前功能。",
                  "Unexpected button count should fall back to generic slot hint");
        }
    }
    complete(app, ReadOutcome{Scan{{target(sample())}, false, {}}, proof(sample()), {}});
    SendMessageW(app.control(dpi_tab), BM_CLICK, 0, 0);

    struct ModelCaption { std::uint16_t pid; const char* reported; const wchar_t* expected; };
    constexpr ModelCaption captions[]{
        {0x4074, "G304 Lightspeed Wireless Gaming Mouse", L"G304 LIGHTSPEED"},
        {0x4074, "G305 Lightspeed Wireless Gaming Mouse", L"G305 LIGHTSPEED"},
        {0x4074, "Lightspeed Wireless Gaming Mouse", L"G304/G305 LIGHTSPEED"},
        {0xc092, "G102 LIGHTSYNC Gaming Mouse", L"G102 LIGHTSYNC"},
        {0xc092, "Logitech G203 LIGHTSYNC Gaming Mouse", L"G203 LIGHTSYNC"},
        {0xc092, "LIGHTSYNC Gaming Mouse", L"G102/G203 LIGHTSYNC"},
        {0xc092, "G2030 LIGHTSYNC Gaming Mouse", L"G102/G203 LIGHTSYNC"},
    };
    auto shared_model = sample();
    shared_model.identity.unit_id = {2, 3, 4, 5};
    for (const auto& model_caption : captions) {
        shared_model.identity.model_id = {static_cast<std::uint8_t>(model_caption.pid >> 8),
            static_cast<std::uint8_t>(model_caption.pid), 0, 0, 0, 0};
        shared_model.connection = model_caption.pid == 0xc092 ? Connection::wired : Connection::wireless;
        shared_model.identity.name = model_caption.reported;
        complete(app, ReadOutcome{Scan{{target(sample()), target(shared_model)}, false, {}}, proof(sample()), {}});
        SendMessageW(selector, CB_GETLBTEXT, 1, reinterpret_cast<LPARAM>(option));
        const auto suffix = shared_model.connection == Connection::wired ? L" · USB" : L" · 接收器";
        check(std::wstring_view(option) == std::wstring(L"2. ") + model_caption.expected + suffix,
              "The selector should distinguish device names that share a model ID");
        choose_device(1);
        check(caption(app.title) == model_caption.expected, "The title should show the selected model name");
        choose_device(0);
    }

    auto g304 = sample();
    g304.identity = {"G304 Lightspeed Wireless Gaming Mouse", {2, 3, 4, 5}, {0x40, 0x74, 0, 0, 0, 0}, Bytes(16, 0x12)};
    g304.connection = Connection::wireless;
    g304.caps.descriptor[5] = 6;
    auto& g304_p1 = g304.sectors.at(1);
    const std::array<std::array<std::uint8_t, 4>, 6> g304_bindings{{
        {0x80, 1, 0, 1}, {0x80, 1, 0, 2}, {0x80, 1, 0, 4},
        {0x80, 1, 0, 8}, {0x80, 1, 0, 16}, {0x90, 5, 0, 0}
    }};
    for (std::size_t i = 0; i < g304_bindings.size(); ++i)
        std::copy(g304_bindings[i].begin(), g304_bindings[i].end(), g304_p1.begin() + 32 + 4 * i);
    seal(g304_p1);
    auto g304_proof = proof(g304);
    g304_proof.wired.connection = Connection::wireless;
    g304_proof.verified_buttons = {1, 2, 3, 4, 5};
    complete(app, ReadOutcome{Scan{{target(g304)}, false, {}}, g304_proof, {}});
    SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
    check(shown(app.mouse_body) && shown(app.control(top_view_id)) && shown(app.control(side_view_id)),
          "G304 mapping page should offer both diagram views");
    check(slot_entry(3) == L"后侧键 · 后退", "G304 dropdown should show physical name and binding");
    // 探针取自 400 × 184 原生画布上可辨认的实体键中心，与生产热点表独立。
    const auto hit_g304 = [&](int x, int y, unsigned expected) {
        SetWindowPos(app.mouse_body, nullptr, 0, 0, 400, 184, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(app.mouse_body, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        check(app.slot == expected && shown(app.control(diagram_first + static_cast<int>(expected))),
              "G304 image click selected the wrong physical control");
    };
    const auto action = app.control(action_id);
    const auto disable_selected = [&] {
        check(SendMessageW(action, CB_GETDROPPEDSTATE, 0, 0), "G304 hotspot did not open the binding selector");
        const auto choice = SendMessageW(action, CB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(L"禁用"));
        check(choice != CB_ERR, "Missing G304 test binding");
        SendMessageW(action, CB_SETCURSEL, static_cast<WPARAM>(choice), 0);
        SendMessageW(action, CB_SHOWDROPDOWN, FALSE, 0);
        SendMessageW(app.hwnd, WM_COMMAND, MAKEWPARAM(action_id, CBN_SELCHANGE), reinterpret_cast<LPARAM>(action));
    };
    SendMessageW(app.control(top_view_id), BM_CLICK, 0, 0);
    check(app.mouse_view == MouseView::top && !shown(app.control(diagram_first + 3)) &&
          !shown(app.control(diagram_first + 4)) && caption(app.control(diagram_first + 5)) == L"顶部 DPI 键",
          "G304 top view should show the primary buttons, wheel and DPI button");
    hit_g304(224, 27, 1);
    hit_g304(175, 27, 0);
    check(!IsWindowEnabled(action), "G304 primary click must stay protected");
    hit_g304(199, 37, 2);
    hit_g304(199, 65, 5);
    disable_selected();
    SendMessageW(app.control(side_view_id), BM_CLICK, 0, 0);
    check(app.mouse_view == MouseView::side && !shown(app.control(diagram_first + 5)) &&
          caption(app.control(diagram_first + 3)) == L"后侧键" && caption(app.control(diagram_first + 4)) == L"前侧键",
          "G304 left view should label the two thumb buttons");
    hit_g304(201, 94, 3);
    hit_g304(198, 65, 4);
    hit_g304(201, 94, 3);
    disable_selected();
    check(app.draft->buttons.size() == 2 && app.draft->buttons.at(3).kind == ActionKind::disabled &&
          app.draft->buttons.at(5).kind == ActionKind::disabled && slot_entry(3) == L"后侧键 · 后退 · 已改",
          "G304 view switch or rebinding changed the wrong slot");
    app.discard();
    complete(app, ReadOutcome{Scan{{target(sample())}, false, {}}, proof(sample()), {}});
    SendMessageW(app.control(rate_tab), BM_CLICK, 0, 0);

    const auto gear = app.control(settings_id), close = app.control(close_action_id), startup = app.control(startup_id);
    const auto battery = bounds(app.battery_icon);
    const auto gear_rect = bounds(gear);
    check(shown(gear) && hit_center(gear) == gear && gear_rect.top >= battery.bottom - app.scale(1) &&
          std::abs((gear_rect.left + gear_rect.right) - (battery.left + battery.right)) <= app.scale(1),
          "Settings should be reachable directly below the battery");
    app.draft->rate_hz = 500;
    app.evidence.reset();
    app.render();
    const auto restore = app.control(restore_id);
    check(!shown(evidence_button) && !IsWindowEnabled(save) && !IsWindowEnabled(restore) &&
          caption(app.message).find(L"右上角「应用设置」选择验证文件夹") != std::wstring::npos,
          "A missing record should block both writes and direct the editor to settings");
    resize(630, 490, 120);
    SendMessageW(gear, BM_CLICK, 0, 0);
    check(app.showing_settings && shown(close) && shown(startup) && !shown(app.control(save_id)) &&
          !shown(app.control(rate_first)) && app.dirty(), "Opening settings should preserve the mouse draft");
    check(!shown(app.settings_notice), "Settings should leave no space for an empty warning");
    check(shown(evidence_button) && shown(app.evidence_status) && !shown(app.evidence_directory) &&
          GetNextDlgTabItem(app.hwnd, close, FALSE) == startup &&
          GetNextDlgTabItem(app.hwnd, startup, FALSE) == evidence_button &&
          caption(app.evidence_status).starts_with(L"尚未载入"),
          "The settings evidence picker should be in the tab order after the startup preference");
    app.reveal_focus(evidence_button);
    check(fully_visible(evidence_button), "The evidence picker cannot be reached in a narrow viewport");
    resize(Window::min_client_width, Window::min_client_height, 144);
    check(!scrollbars() && fully_visible(evidence_button), "The compact settings page clips the evidence picker");
    const auto check_updates = app.control(check_update_id), automatic = app.control(auto_update_id);
    RECT help_area{};
    GetClientRect(app.evidence_help, &help_area);
    auto help_text_bounds = help_area;
    const auto help_dc = GetDC(app.evidence_help);
    const auto old_font = SelectObject(help_dc, app.small_font);
    DrawTextW(help_dc, caption(app.evidence_help).c_str(), -1, &help_text_bounds,
              DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(help_dc, old_font);
    ReleaseDC(app.evidence_help, help_dc);
    check(help_text_bounds.bottom <= help_area.bottom, "Folder instructions are clipped at minimum width");
    const auto repo = app.control(repository_id);
    const auto repo_rect = bounds(repo);
    check(fully_visible(automatic) && shown(check_updates) && shown(repo) &&
          caption(repo) == L"GitHub 仓库" &&
          std::abs((repo_rect.right - repo_rect.left) - (repo_rect.bottom - repo_rect.top)) <= 1 &&
          repo_rect.top == bounds(check_updates).top && repo_rect.bottom == bounds(check_updates).bottom &&
          !shown(app.control(release_id)) && !app.pending_update.valid() &&
          caption(app.evidence_help).find(L"validation.txt") != std::wstring::npos,
          "Compact settings should explain the required files and expose manual checks with auto-checks off");
    {
        const int w = repo_rect.right - repo_rect.left, h = repo_rect.bottom - repo_rect.top;
        HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* raw = nullptr;
        HBITMAP bmp = mdc ? CreateDIBSection(sdc, &info, DIB_RGB_COLORS, &raw, nullptr, 0) : nullptr;
        check(mdc && bmp && raw, "Cannot create repository icon fixture");
        const auto old = SelectObject(mdc, bmp);
        DRAWITEMSTRUCT dis{};
        dis.CtlType = ODT_BUTTON;
        dis.CtlID = repository_id;
        dis.hwndItem = repo;
        dis.hDC = mdc;
        dis.rcItem = {0, 0, w, h};
        app.draw_item(dis, app.color);
        GdiFlush();
        bool saw_icon = false, saw_face = false;
        const auto* px = static_cast<const std::uint32_t*>(raw);
        for (int i = 0; i < w * h; ++i) {
            const COLORREF c = RGB((px[i] >> 16) & 0xff, (px[i] >> 8) & 0xff, px[i] & 0xff);
            if (c == app.color.text) saw_icon = true;
            if (c == app.color.raised) saw_face = true;
        }
        SelectObject(mdc, old);
        DeleteObject(bmp);
        DeleteDC(mdc);
        ReleaseDC(nullptr, sdc);
        check(saw_icon && saw_face, "Repository icon button should draw the GitHub mark over the button surface");
    }
    const auto finish_check = [&] {
        check(app.pending_update.valid() && !IsWindowEnabled(check_updates), "A request should disable repeat clicks");
        app.pending_update.wait();
        MSG msg{};
        check(GetMessageW(&msg, app.hwnd, update_done, update_done) > 0, "Missing update completion");
        DispatchMessageW(&msg);
    };
    SendMessageW(check_updates, BM_CLICK, 0, 0);
    finish_check();
    check(backend.saved_updates.latest_tag == L"v1000.0.0" && fully_visible(app.control(release_id)) &&
          bounds(check_updates).right < bounds(app.control(release_id)).left &&
          bounds(app.control(release_id)).right < bounds(app.control(repository_id)).left &&
          caption(app.update_status).find(L"v1000.0.0") != std::wstring::npos && app.dirty(),
          "Manual checks should expose a newer release without affecting the draft");
    SendMessageW(automatic, BM_CLICK, 0, 0);
    check(backend.saved_updates.automatic && !app.pending_update.valid(), "Recent manual check should suppress auto-check");
    app.updates.last_attempt = 0;
    app.lookup_release = [] { return ReleaseResult{{}, L"无法连接 GitHub"}; };
    app.check_update(false);
    finish_check();
    check(IsWindowEnabled(check_updates) && shown(app.control(release_id)) &&
          caption(app.update_status).find(L"无法连接") != std::wstring::npos &&
          !backend.saved_updates.due(backend.saved_updates.last_attempt + 86399) &&
          backend.saved_updates.due(backend.saved_updates.last_attempt + 86400),
          "Offline checks should preserve the release link, allow manual retry and limit automatic traffic");
    app.lookup_release = [] { return ReleaseResult{std::wstring(L"v") + application_version, {}}; };
    SendMessageW(check_updates, BM_CLICK, 0, 0);
    finish_check();
    check(!shown(app.control(release_id)) && caption(app.update_status) == L"未发现新版本。",
          "A successful retry should compare against the build version and clear an obsolete update");

    const std::filesystem::path evidence_path{L"fixture\\verified mouse"};
    complete(app, ImportedEvidence{proof(other), evidence_path, true});
    check(caption(app.evidence_status).find(L"不匹配") != std::wstring::npos &&
          caption(app.evidence_directory) == evidence_path.wstring() && shown(app.evidence_directory) &&
          caption(app.message).find(L"应用设置") != std::wstring::npos &&
          !IsWindowEnabled(save) && !IsWindowEnabled(restore),
          "A loaded record for a different mouse should show its path and keep both writes blocked");
    app.importing_evidence = true;
    complete(app, Failure{L"fixture import failure", {}});
    check(caption(app.evidence_status).find(L"fixture import failure") != std::wstring::npos &&
          caption(app.evidence_directory) == evidence_path.wstring(),
          "The settings page should report failed imports and preserve the previous directory");
    const auto language = app.control(language_id);
    const auto choose_language = [&](Language value) {
        SendMessageW(language, CB_SETCURSEL, static_cast<WPARAM>(value), 0);
        SendMessageW(app.hwnd, WM_COMMAND, MAKEWPARAM(language_id, CBN_SELENDOK), reinterpret_cast<LPARAM>(language));
    };
    check(GetNextDlgTabItem(app.hwnd, evidence_button, FALSE) == language &&
          GetNextDlgTabItem(app.hwnd, language, FALSE) == check_updates &&
          bounds(app.evidence_status).bottom <= bounds(language).top &&
          bounds(language).bottom < bounds(app.version_label).top, "Language selector is out of order");
    choose_language(Language::english);
    {
        const auto dc = GetDC(restore);
        check(dc != nullptr, "Could not measure the Restore backup button");
        const auto previous = SelectObject(dc, app.normal_font);
        const auto label = caption(restore);
        SIZE text{};
        const bool measured = GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()), &text);
        SelectObject(dc, previous);
        ReleaseDC(restore, dc);
        const auto rect = bounds(restore);
        check(measured && text.cx + 2 * app.scale(3) <= rect.right - rect.left,
              "English Restore backup label should fit without truncation");
    }
    check(backend.saved_language == Language::english && caption(app.page_title) == L"App settings" &&
          caption(app.language_label) == L"Language" && caption(close) == L"Ask every time" &&
          caption(check_updates) == L"Check for updates" && fully_visible(automatic),
          "Changing language should refresh the current controls in place");
    check(caption(app.update_status) == L"You are up to date." &&
          caption(app.evidence_status) == L"Could not load the selected validation files. fixture import failure" &&
          caption(app.evidence_directory) == evidence_path.wstring(),
          "Cached results should change language and retain paths and raw error details");
    backend.fail_settings_write = true;
    choose_language(Language::chinese);
    check(backend.saved_language == Language::english && caption(language) == L"English" &&
          caption(app.settings_notice).starts_with(L"Could not save") && fully_visible(automatic),
          "A failed language change should retain the previous selection and show an error");
    backend.fail_settings_write = false;
    check(Window(instance, backend).tr.language == Language::english,
          "A new editor must load the previously selected language");

    SendMessageW(app.control(settings_back_id), BM_CLICK, 0, 0);
    check(app.page == Page::rate && caption(app.page_title) == L"Polling rate" &&
          caption(app.rate_current).find(L"500 Hz") != std::wstring::npos &&
          caption(app.message).starts_with(L"Unsaved changes") && !IsWindowEnabled(save),
          "Changing language must preserve the draft and its write restrictions");
    SendMessageW(app.control(mapping_tab), BM_CLICK, 0, 0);
    check(caption(app.page_title) == L"Primary-layer button mapping" && slot_entry(0).starts_with(L"Left button"),
          "Physical button names must follow the editor language");
    SendMessageW(app.control(dpi_tab), BM_CLICK, 0, 0);
    check(caption(app.dpi_labels[0]) == L"Stage 1" && caption(app.control(dpi_enable_first)) == L"Enable stage 1" &&
          app.tray_tip().starts_with(L"Battery: "), "DPI and tray controls should use English");
    SendMessageW(app.control(rate_tab), BM_CLICK, 0, 0);
    SendMessageW(gear, BM_CLICK, 0, 0);
    choose_language(Language::chinese);
    check(caption(app.page_title) == L"应用设置" && caption(language) == L"简体中文" &&
          app.draft->rate_hz == 500 && !backend.last_write, "Switching back should keep the draft");
    app.importing_evidence = true;
    complete(app, ImportedEvidence{proof(sample()), evidence_path, true});
    check(shown(evidence_button) && caption(evidence_button) == L"更换验证文件夹" &&
          caption(app.evidence_status).find(L"适用于当前鼠标") != std::wstring::npos,
          "Importing matching evidence should show a usable record and a replacement action");

    // 原生列表的确认通知与鼠标选择走同一持久化入口。
    const auto choose_close = [&](int index) {
        SendMessageW(close, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
        SendMessageW(app.hwnd, WM_COMMAND, MAKEWPARAM(close_action_id, CBN_SELENDOK), reinterpret_cast<LPARAM>(close));
    };
    check(SendMessageW(close, CB_GETCURSEL, 0, 0) == 0, "Unconfigured closing mode should show Ask every time");
    choose_close(3);
    check(backend.saved_close == CloseAction::taskbar_and_tray && app.close_action == backend.saved_close,
          "Closing mode should persist as soon as a choice is confirmed");
    SendMessageW(startup, BM_CLICK, 0, 0);
    check(backend.saved_startup == true && SendMessageW(startup, BM_GETCHECK, 0, 0) == BST_CHECKED,
          "Startup checkbox should register the preference");
    backend.fail_settings_write = true;
    choose_close(2);
    check(backend.saved_close == app.close_action && SendMessageW(close, CB_GETCURSEL, 0, 0) == 3 &&
          !app.settings_error.empty(), "Failed close preference writes should restore the previous choice");
    SendMessageW(startup, BM_CLICK, 0, 0);
    check(backend.saved_startup == true && SendMessageW(startup, BM_GETCHECK, 0, 0) == BST_CHECKED &&
          !app.settings_error.empty() && shown(app.settings_notice), "Failed startup writes should show a warning and restore the checkbox");
    check(fully_visible(automatic), "A warning and selected directory should still leave the update controls reachable");
    backend.fail_settings_write = false;
    SendMessageW(startup, BM_CLICK, 0, 0);
    check(backend.saved_startup == false && app.settings_error.empty() && !shown(app.settings_notice),
          "A successful retry should clear and hide the startup warning");
    SendMessageW(app.control(settings_back_id), BM_CLICK, 0, 0);
    check(!app.showing_settings && app.page == Page::rate && shown(save) && app.dirty() &&
          !shown(evidence_button) && !shown(app.evidence_status) && !shown(app.evidence_directory) &&
          IsWindowEnabled(save) && IsWindowEnabled(restore) && !backend.last_write,
          "Returning from settings should restore the editor tab, preserve the draft and unlock both actions");

    // 点击保存时定时核对仍在进行。下一次点击不能悄悄改变本次提交的内容。
    backend.saved = app.base->snapshot;
    backend.sensor = backend.saved.current_dpi;
    app.dispatch(WM_TIMER, profile_timer, 0);
    SendMessageW(save, BM_CLICK, 0, 0);
    SendMessageW(app.control(rate_first), BM_CLICK, 0, 0);
    while (app.worker.joinable()) app.accept_result();
    check(backend.last_write.has_value(), "Save did not resume after the background check");
    check(backend.last_write->patch.rate_hz == 500 && !app.dirty() &&
          app.draft->rate_hz == 500 && IsWindowEnabled(app.control(rate_first)),
          "An edit after clicking Save leaked into a request waiting for the background check");
    SendMessageW(app.control(rate_first), BM_CLICK, 0, 0);

    app.has_tray = true;
    SendMessageW(app.hwnd, WM_CLOSE, 0, 0);
    check(!app.hidden && IsWindowVisible(app.hwnd) && IsIconic(app.hwnd) && app.has_tray && app.dirty(),
          "Taskbar and tray close should leave a native minimized window and preserve the draft");
    app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
    while (app.worker.joinable()) app.accept_result();
    check(!IsIconic(app.hwnd) && app.dirty(), "Tray should restore the taskbar-minimized window");
    app.close_action = CloseAction::tray;
    SendMessageW(app.hwnd, WM_CLOSE, 0, 0);
    check(app.hidden && !IsWindowVisible(app.hwnd) && app.has_tray && app.dirty(),
          "Tray-only close should hide the native window and preserve the draft");
    app.dispatch(tray_event, 0, WM_LBUTTONDBLCLK);
    while (app.worker.joinable()) app.accept_result();
    app.discard();
    check(!app.dirty(), "Discard should clear the fixture draft before testing exit");
    app.close_action = CloseAction::exit;
    SendMessageW(app.hwnd, WM_CLOSE, 0, 0);
    check(!IsWindow(app.hwnd), "Exit mode should destroy a clean editor window");

}

/** 验证托盘菜单及子菜单在真实测量与绘制路径下保持左右边距对称、纯白表面和浅色边框，且不回退为旧式阴影。 */
void check_tray_menu_symmetry() {
    Backend backend;
    backend.charge = BatteryStatus{46, false};
    const auto instance = GetModuleHandleW(nullptr);
    Window app(instance, backend);
    app.hwnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    check(app.hwnd != nullptr, "Cannot create tray menu fixture window");
    struct FixtureWindow { HWND handle; ~FixtureWindow() { DestroyWindow(handle); } } fixture{app.hwnd};

    DWORD corner = DWMWCP_ROUNDSMALL;
    const bool round_small_supported = SUCCEEDED(DwmSetWindowAttribute(
        app.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner)));
    constexpr COLORREF border_color = RGB(230, 230, 230);
    const bool dwm_border_supported = round_small_supported && SUCCEEDED(DwmSetWindowAttribute(
        app.hwnd, DWMWA_BORDER_COLOR, &border_color, sizeof(border_color)));

    struct ProbeState {
        Window& app;
        bool dwm_border_supported = false;
        int main_rc_width = 0;
        int sub_rc_width = 0;
        int main_expected = 0;
        int sub_expected = 0;
        int sampled_menus = 0;
        bool saw_theme = false;
        bool opened_sub = false;
        bool saw_legacy_shadow = false;
        bool white_surface_ok = true;
    } probe{app, dwm_border_supported};

    SetWindowSubclass(app.hwnd, [](HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ctx) -> LRESULT {
        auto& state = *reinterpret_cast<ProbeState*>(ctx);
        if (message == WM_MEASUREITEM) return state.app.dispatch(message, w, l);
        if (message == WM_DRAWITEM) {
            const auto& dis = *reinterpret_cast<const DRAWITEMSTRUCT*>(l);
            if (dis.CtlType == ODT_MENU && dis.itemData) {
                const auto* item = reinterpret_cast<const TrayMenuItem*>(dis.itemData);
                const int width = static_cast<int>(dis.rcItem.right - dis.rcItem.left);
                const int expected = 2 * item->padding + item->max_text_width;
                if (item->text.starts_with(L"配置 ")) {
                    state.sub_rc_width = width;
                    state.sub_expected = expected;
                } else {
                    state.main_rc_width = width;
                    state.main_expected = expected;
                }
            }
            return state.app.dispatch(message, w, l);
        }
        if (message == WM_TIMER && w == 99) {
            EnumWindows([](HWND win, LPARAM param) -> BOOL {
                DWORD pid = 0;
                GetWindowThreadProcessId(win, &pid);
                if (pid != GetCurrentProcessId()) return TRUE;
                wchar_t cls[32]{};
                if (GetClassNameW(win, cls, static_cast<int>(std::size(cls))) &&
                    std::wcscmp(cls, L"SysShadow") == 0 && IsWindowVisible(win)) {
                    *reinterpret_cast<bool*>(param) = true;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&state.saw_legacy_shadow));

            const auto inspect_menu_surface = [&](HWND menu) {
                if (!state.app.tray_theme) return;
                state.saw_theme = true;
                RECT rc{};
                if (!GetWindowRect(menu, &rc)) return;
                const int width = static_cast<int>(rc.right - rc.left);
                const int height = static_cast<int>(rc.bottom - rc.top);
                if (width < 8 || height < 8) return;
                const auto sdc = GetDC(nullptr);
                if (!sdc) return;
                const auto mdc = CreateCompatibleDC(sdc);
                const auto bmp = CreateCompatibleBitmap(sdc, width, height);
                if (mdc && bmp) {
                    const auto old = SelectObject(mdc, bmp);
                    if (PrintWindow(menu, mdc, 0)) {
                        ++state.sampled_menus;
                        constexpr COLORREF white = RGB(255, 255, 255);
                        const COLORREF expected_outer = state.dwm_border_supported ? white : border_color;
                        const bool outer_ok = GetPixel(mdc, 0, 0) == expected_outer;
                        const bool inner_ok = GetPixel(mdc, 1, 1) == white &&
                            GetPixel(mdc, 2, 2) == white &&
                            GetPixel(mdc, width / 2, 1) == white &&
                            GetPixel(mdc, width / 2, height - 2) == white &&
                            GetPixel(mdc, width / 2, 3) == white &&
                            GetPixel(mdc, 3, height / 2) == white;
                        if (!outer_ok || !inner_ok) state.white_surface_ok = false;
                    }
                    SelectObject(mdc, old);
                }
                if (bmp) DeleteObject(bmp);
                if (mdc) DeleteDC(mdc);
                ReleaseDC(nullptr, sdc);
            };

            if (!state.opened_sub) {
                state.opened_sub = true;
                EnumThreadWindows(GetCurrentThreadId(), [](HWND menu, LPARAM) -> BOOL {
                    wchar_t name[16]{};
                    if (!IsWindowVisible(menu) || !GetClassNameW(menu, name, 16) ||
                        std::wcscmp(name, L"#32768") != 0) return TRUE;
                    for (int i = 0; i < 8; ++i) {
                        PostMessageW(menu, WM_KEYDOWN, VK_DOWN, 0);
                        PostMessageW(menu, WM_KEYUP, VK_DOWN, 0);
                    }
                    PostMessageW(menu, WM_KEYDOWN, VK_RIGHT, 0);
                    PostMessageW(menu, WM_KEYUP, VK_RIGHT, 0);
                    return FALSE;
                }, 0);
                return 0;
            }
            struct MenuCollector {
                const decltype(inspect_menu_surface)& inspect;
            } collector{inspect_menu_surface};
            EnumThreadWindows(GetCurrentThreadId(), [](HWND menu, LPARAM param) -> BOOL {
                wchar_t name[16]{};
                if (!IsWindowVisible(menu) || !GetClassNameW(menu, name, 16) ||
                    std::wcscmp(name, L"#32768") != 0) return TRUE;
                reinterpret_cast<MenuCollector*>(param)->inspect(menu);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&collector));
            KillTimer(hwnd, 99);
            PostMessageW(hwnd, WM_CANCELMODE, 0, 0);
            return 0;
        }
        return DefSubclassProc(hwnd, message, w, l);
    }, 2, reinterpret_cast<DWORD_PTR>(&probe));

    app.theme();
    read(app, sample());
    SetTimer(app.hwnd, 99, 60, nullptr);
    app.tray_menu(POINT{100, 100}, false);

    check(probe.main_rc_width > 0 && std::abs(probe.main_rc_width - probe.main_expected) <= 2,
          "Main tray menu width drifted from symmetric target");
    check(probe.sub_rc_width > 0 && std::abs(probe.sub_rc_width - probe.sub_expected) <= 2,
          "Tray profile submenu width drifted from symmetric target");
    check(!probe.saw_theme || (probe.sampled_menus >= 2 && probe.white_surface_ok),
          "Tray menu and submenu should paint pure white client and non-client surface");
    // 在支持 DWMWCP_ROUNDSMALL 的 Windows 11 上，不得退回到仅偏右下角的旧式 SysShadow。
    check(!round_small_supported || !probe.saw_legacy_shadow,
          "Owner-drawn tray menu fell back to the directional legacy SysShadow");
}

void check_evidence_record_names() {
    const auto dir = std::filesystem::temp_directory_path() /
        ("lgh-evidence-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    check(std::filesystem::create_directory(dir), "Cannot reserve a private directory for test evidence");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{dir};

    auto wired = sample();
    wired.connection = Connection::wired;
    auto wireless = wired;
    wireless.connection = Connection::wireless;
    write_snapshot(dir / L"wired.lghsnap", wired);
    write_snapshot(dir / L"wireless.lghsnap", wireless);

    auto backend = make_live_backend();
    const auto write_record = [&](const wchar_t* name, const char* text) {
        std::ofstream file(dir / name);
        file << text;
    };

    bool missing_failed = false;
    try { (void)backend->load_evidence(dir); }
    catch (const Error&) { missing_failed = true; }
    check(missing_failed, "Loading a folder without validation.txt or acceptance.txt should fail");

    write_record(L"acceptance.txt", "layout-confirmed\nbutton 1\n");
    const auto legacy = backend->load_evidence(dir);
    check(legacy.verified_buttons == std::vector<unsigned>{1},
          "Live backend should keep loading legacy acceptance.txt folders");

    write_record(L"validation.txt", "layout-confirmed\nbutton 2\n");
    const auto current = backend->load_evidence(dir);
    check(current.verified_buttons == std::vector<unsigned>{2},
          "Live backend should prefer validation.txt over legacy acceptance.txt");

    const auto receiver_dir = dir / L"receiver-only";
    std::filesystem::create_directory(receiver_dir);
    std::filesystem::copy_file(dir / L"validation.txt", receiver_dir / L"validation.txt");
    wireless.identity.model_id = {0x40, 0x74, 0, 0, 0, 0};
    wireless.identity.name = "G304 LIGHTSPEED";
    write_snapshot(receiver_dir / L"wireless.lghsnap", wireless);
    // 两次有效采集的存储相同，运行 DPI 可以不同，用它确认第二份文件确实被读入。
    auto repeat = wireless;
    repeat.current_dpi = 800;
    write_snapshot(receiver_dir / L"wireless-repeat.lghsnap", repeat);
    const auto receiver = backend->load_evidence(receiver_dir);
    check(receiver.wired == wireless && receiver.second == repeat &&
          receiver.verified_buttons == std::vector<unsigned>{2},
          "Live backend should load both independent receiver captures and their validation record");
}
}

int main() {
    try {
        TestDesktop desktop;
        check(desktop.isolated && SetThreadDesktop(desktop.isolated), "Cannot isolate the editor test desktop");
        check_photos();
        for (const auto& layout : physical_layouts) {
            Identity id;
            id.model_id = {static_cast<std::uint8_t>(layout.wireless_pid >> 8), static_cast<std::uint8_t>(layout.wireless_pid),
                           static_cast<std::uint8_t>(layout.usb_pid >> 8), static_cast<std::uint8_t>(layout.usb_pid), 0, 0};
            const auto labels = button_guide_labels(mouse_model(id), static_cast<unsigned>(layout.names.size()), {Language::chinese});
            const auto english = button_guide_labels(mouse_model(id), static_cast<unsigned>(layout.names.size()), {Language::english});
            check(english.size() == labels.size() &&
                  std::equal(labels.begin(), labels.end(), english.begin(), [](const auto& zh, const auto& en) {
                      return zh.id == en.id && zh.caption != en.caption;
                  }), "Translated physical prompts must retain the IDs used to resume observation logs");
            check(labels.size() == layout.min_buttons && !labels.front().id.starts_with("User button"),
                  "Native guide should name only physical buttons on catalogued mice");
        }
        check_evidence_record_names();
        check_unpublished_copy();
        check_unverified_device_selection();
        check_discard_external_change();
        check_dpi_preview();
        check_dpi_recovery(true);
        check_dpi_recovery(false);
        check_preview_retry_baseline();
        check_tray_profile_selection(false);
        check_tray_profile_selection(true);
        check_failed_save_on_reopen();
        check_mouse_profile_on_reopen();
        check_tray_battery();
        check_mouse_profile_sync(WM_CONTEXTMENU);
        check_mouse_profile_sync(WM_LBUTTONUP);
        check_profile_sync_during_preview();
        check_failed_profile_check();
        check_native_controls();
        check_tray_menu_symmetry();
        Backend backend;
        Window app(nullptr, backend);
        const auto original = sample();
        read(app, original);
        check(app.matches_latest() && app.access_issue().empty() && !app.dirty(), "Initial editor state");

        app.draft->rate_hz = 500;
        auto reconnected = original;
        reconnected.connection = Connection::wired;
        read(app, reconnected);
        check(app.matches_latest() && app.dirty() && app.base->snapshot.connection == Connection::wired, "Reconnection lost matching draft");

        Patch edit;
        edit.sector = 1;
        edit.rate_hz = 250;
        auto external = reconnected;
        external.sectors.at(1) = apply_patch(reconnected, edit);
        external.rate_ms = 4;
        read(app, external);
        check(!app.matches_latest() && app.dirty() && !app.access_issue().empty() && app.draft->rate_hz == 500, "External change rebased draft");

        app.discard();
        check(app.matches_latest() && !app.dirty() && app.draft->original.rate_hz == 250, "Discard did not adopt new baseline");

        app.draft->rate_hz = 500;
        complete(app, SaveResult{SaveState::uncertain, "unplugged", "test.lghbackup"}, true);
        check(app.dirty() && !app.matches_latest() && !app.access_issue().empty(), "Uncertain write allowed retry");
        read(app, external, true);
        check(app.dirty() && app.matches_latest() && !app.access_issue().empty(), "Conflict failed to block writing");
        read(app, external);
        check(app.access_issue().empty(), "Conflict gate did not clear after reload");

        auto saved = external;
        saved.sectors.at(1) = apply_patch(external, app.draft->patch(1));
        saved.rate_ms = 2;
        complete(app, SaveResult{SaveState::success, "verified", "test.lghbackup", saved}, true);
        check(app.matches_latest() && !app.dirty() && app.base->snapshot == saved && app.draft->rate_hz == 500, "Verified write failed to update baseline");

        auto damaged = saved;
        damaged.sectors.at(1)[20] ^= 1;
        read(app, damaged);
        check(app.damaged == 1 && !app.draft && app.access_issue().empty(), "Repairable CRC did not offer guarded restore");

        {
            // 未收录但兼容的鼠标允许解锁写入，但回退到槽位编号列表，并在导入验证目录与首次写入时各弹窗确认一次。
            auto unlisted = sample();
            unlisted.identity.name = "USB Gaming Mouse";
            unlisted.identity.unit_id = {0xaa, 0xbb, 0xcc, 0xdd};
            unlisted.identity.model_id = {0xc0, 0x7e, 0, 0, 0, 0};
            unlisted.connection = Connection::wired;
            unlisted.caps.descriptor[1] = 2;
            check_unlisted_preview(unlisted);

            Backend unlisted_backend;
            unlisted_backend.saved = unlisted;
            unlisted_backend.sensor = unlisted.current_dpi;
            const auto instance = GetModuleHandleW(nullptr);
            Window uapp(instance, unlisted_backend);
            INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
            InitCommonControlsEx(&common);
            uapp.hwnd = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 1048, 763,
                                        nullptr, nullptr, instance, nullptr);
            check(uapp.hwnd != nullptr, "Cannot create unlisted fixture window");
            struct FixtureWindow { HWND handle; ~FixtureWindow() { DestroyWindow(handle); } } fixture{uapp.hwnd};
            SetWindowSubclass(uapp.hwnd, forward_editor_commands, 1, reinterpret_cast<DWORD_PTR>(&uapp));
            uapp.theme();
            uapp.create_view();

            complete(uapp, ReadOutcome{Scan{{target(unlisted)}, false, {}}, {}, {}});
            SendMessageW(uapp.control(mapping_tab), BM_CLICK, 0, 0);
            wchar_t slot_buf[128]{};
            SendMessageW(uapp.control(slot_id), CB_GETLBTEXT, 0, reinterpret_cast<LPARAM>(slot_buf));
            check(std::wstring(slot_buf).rfind(L"槽位 0 · ", 0) == 0 &&
                  (GetWindowLongPtrW(uapp.mouse_body, GWL_STYLE) & WS_VISIBLE) == 0,
                  "Unlisted mouse should fall back to numbered slots without a device diagram");

            unsigned prompts = 0;
            int next_reply = IDCANCEL;
            uapp.confirm_override = [&](std::wstring_view, std::wstring_view) { ++prompts; return next_reply; };

            const std::filesystem::path unlisted_dir{L"fixture\\unlisted-wired"};
            uapp.importing_evidence = true;
            complete(uapp, ImportedEvidence{proof(unlisted), unlisted_dir, true});
            check(prompts == 1 && !uapp.evidence && uapp.evidence_path.empty() &&
                  uapp.confirmed_unlisted_writes.empty(),
                  "Canceling unlisted validation folder confirmation should keep previous state intact");

            next_reply = IDYES;
            uapp.importing_evidence = true;
            complete(uapp, ImportedEvidence{proof(unlisted), unlisted_dir, true});
            check(prompts == 2 && uapp.evidence && uapp.evidence_path == unlisted_dir &&
                  uapp.confirmed_unlisted_writes.empty(),
                  "Confirming unlisted validation folder should adopt evidence without waiving first-save prompt");

            next_reply = IDCANCEL;
            uapp.draft->rate_hz = 500;
            uapp.save();
            check(prompts == 3 && !uapp.worker.joinable() && !unlisted_backend.last_write &&
                  uapp.confirmed_unlisted_writes.empty(),
                  "Canceling first-save confirmation must block writing to an unlisted mouse");

            next_reply = IDYES;
            uapp.save();
            while (uapp.worker.joinable()) uapp.accept_result();
            check(prompts == 4 && unlisted_backend.last_write && !uapp.dirty() &&
                  uapp.confirmed_unlisted_writes.size() == 1,
                  "Confirming first save should write to an unlisted mouse and cache confirmation");

            uapp.draft->rate_hz = 250;
            uapp.save();
            while (uapp.worker.joinable()) uapp.accept_result();
            check(prompts == 4 && unlisted_backend.last_write &&
                  unlisted_backend.last_write->patch.rate_hz == 250 && !uapp.dirty(),
                  "Subsequent saves on the same unlisted mouse should not prompt again");

            auto unlisted2 = unlisted;
            unlisted2.identity.unit_id = {0x11, 0x22, 0x33, 0x44};
            unlisted_backend.saved = unlisted2;
            unlisted_backend.sensor = unlisted2.current_dpi;
            complete(uapp, ReadOutcome{Scan{{target(unlisted2)}, false, {}}, proof(unlisted2), {}});
            next_reply = IDCANCEL;
            uapp.switch_runtime(1, 2);
            check(prompts == 5 && !uapp.worker.joinable() && uapp.confirmed_unlisted_writes.size() == 1,
                  "Tray selection must respect a new device's first-write cancellation");
            next_reply = IDYES;
            uapp.draft->rate_hz = 500;
            uapp.save();
            while (uapp.worker.joinable()) uapp.accept_result();
            check(prompts == 6 && uapp.confirmed_unlisted_writes.size() == 2 && !uapp.dirty(),
                  "A different unlisted mouse unit_id should require its own first-save confirmation");
            uapp.confirmed_unlisted_writes.clear();
            SendMessageW(uapp.control(dpi_tab), BM_CLICK, 0, 0);
            RECT track{};
            GetClientRect(uapp.dpi_track, &track);
            const auto x = static_cast<int>(std::lround(36 + (track.right - 72) * 0.66 * (2000 - 100) / (4000 - 100)));
            bool released = false;
            uapp.confirm_override = [&](std::wstring_view, std::wstring_view) {
                released = GetCapture() != uapp.dpi_track && uapp.dragging < 0;
                return IDCANCEL;
            };
            SendMessageW(uapp.dpi_track, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, uapp.dpi_axis_y));
            SendMessageW(uapp.dpi_track, WM_LBUTTONUP, 0, MAKELPARAM(x, uapp.dpi_axis_y));
            check(released && uapp.draft->active_dpi == 2 && !uapp.worker.joinable() && unlisted_backend.previews.empty(),
                  "An unlisted DPI drag kept mouse capture while requesting consent");
            uapp.confirm_override = [&](std::wstring_view, std::wstring_view) {
                uapp.base.reset();
                return IDYES;
            };
            check(!uapp.confirm_unlisted_write() && uapp.confirmed_unlisted_writes.empty(),
                  "Disconnecting while the confirmation is open must invalidate consent");
        }

        std::cout << "Editor read, draft, conflict, write and recovery transitions passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
