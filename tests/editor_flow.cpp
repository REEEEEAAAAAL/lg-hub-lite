#include "../src/gui.hpp"
#include <cmath>
#include <commctrl.h>
#include <iostream>

using namespace lgh;
using namespace lgh::gui;

namespace {
void check(bool passed, const char* message) { if (!passed) throw std::runtime_error(message); }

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
    auto wired = s, wireless = s;
    wired.connection = Connection::wired;
    wireless.connection = Connection::wireless;
    return {wired, wireless, {0, 1}, {{ActionKind::disabled}}, true};
}
ConnectedDevice target(const Snapshot& s) {
    return {{L"test-path", 0x046d, 0xc547, 0xff00, 2, 20, 20, L"fixture"}, 1, s};
}
struct Backend final : EditorBackend {
    Snapshot saved = sample();
    std::uint16_t sensor = saved.current_dpi;
    std::vector<std::uint16_t> previews;
    std::optional<WriteRequest> last_write;
    std::optional<std::uint16_t> lose_preview_reply;
    bool fail_next_restore = false;
    Scan scan() override {
        auto current = saved;
        current.current_dpi = sensor;
        return {{target(current)}, false, {}};
    }
    SaveResult write(const WriteRequest& request) override {
        last_write = request;
        saved = request.base.snapshot;
        check(sensor == saved.current_dpi, "Saving should end the runtime preview first");
        saved.sectors.at(request.patch.sector) = apply_patch(saved, request.patch);
        const auto settings = profile_settings(saved, request.patch.sector);
        saved.dpi_index = request.active_dpi.value_or(settings.dpi.default_index);
        sensor = saved.current_dpi = settings.dpi.values[saved.dpi_index];
        return {SaveState::success, "verified", "test.lghbackup", saved};
    }
    std::optional<std::uint16_t> preview_dpi(const ConnectedDevice&, std::uint16_t expected,
                                             std::uint16_t value, bool restoring) override {
        check(restoring || sensor == expected, "Preview did not carry forward the actual DPI");
        previews.push_back(value);
        if (restoring && fail_next_restore) {
            fail_next_restore = false;
            throw Error(Errc::disconnected, "Cannot restore until reconnect");
        }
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
    CloseAction close_preference() override { return CloseAction::ask; }
    bool remember_close(CloseAction) override { return true; }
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

/** 两张实物图都须以透明竖图嵌入 EXE。检查资源能由正式绘制路径使用的 Win32 API 加载。 */
void check_photos() {
    for (int id : {201, 202}) {
        const auto photo = static_cast<HBITMAP>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id),
                                                          IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
        BITMAP bitmap{};
        const auto loaded = photo && GetObjectW(photo, sizeof(bitmap), &bitmap) == sizeof(bitmap);
        if (photo) DeleteObject(photo);
        check(loaded && bitmap.bmWidth > 0 && bitmap.bmHeight > bitmap.bmWidth && bitmap.bmBitsPixel == 32,
              "A vertical mouse photo is missing or has the wrong bitmap format");
    }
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

LRESULT CALLBACK forward_editor_commands(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR context) {
    if (message == WM_COMMAND || message == WM_DRAWITEM || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT)
        return reinterpret_cast<Window*>(context)->dispatch(message, w, l);
    return DefSubclassProc(hwnd, message, w, l);
}

/** 以原生子窗口的命中和通知验证输入框、标尺、按键标注的入口，无需向系统注入输入。 */
void check_native_controls() {
    Backend backend;
    const auto instance = GetModuleHandleW(nullptr);
    Window app(instance, backend);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    app.hwnd = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 1048, 763,
                               nullptr, nullptr, instance, nullptr);
    check(app.hwnd != nullptr, "Cannot create fixture window");
    struct FixtureWindow { HWND handle; ~FixtureWindow() { DestroyWindow(handle); } } fixture{app.hwnd};
    SetWindowSubclass(app.hwnd, forward_editor_commands, 1, reinterpret_cast<DWORD_PTR>(&app));
    app.theme();
    app.create_view();
    read(app, sample());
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
    check(label_box.top - track_box.bottom >= 16, "DPI fields should have breathing room below the track");
    const auto dc = GetDC(edit);
    SendMessageW(app.hwnd, WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(edit));
    const auto input_tint = GetTextColor(dc);
    SendMessageW(app.hwnd, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(app.dpi_labels[1]));
    const auto label_tint = GetTextColor(dc);
    ReleaseDC(edit, dc);
    check(input_tint == app.dpi_tint(1) && label_tint == input_tint, "DPI field and label differ from the track color");
    const auto click_edit = [&](unsigned position) {
        const auto point = SendMessageW(edit, EM_POSFROMCHAR, position, 0);
        SendMessageW(edit, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(edit, WM_LBUTTONUP, 0, point);
        DWORD first = 0, last = 0;
        SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&first), reinterpret_cast<LPARAM>(&last));
        check(first == position && last == position, "Native DPI input lost the requested caret position");
    };
    click_edit(1);
    while (app.worker.joinable()) app.accept_result();
    check(app.applied_dpi_slot() == 1 && backend.sensor == 1500, "Clicking the DPI input did not preview");
    click_edit(3);
    SendMessageW(edit, EM_SETSEL, 1, 2);
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"8"));
    while (app.worker.joinable()) app.accept_result();
    check(backend.sensor == 1800 && app.draft->dpi.values[1] == 1800 &&
          SendMessageW(edit, EM_GETSEL, 0, 0) == MAKELRESULT(2, 2),
          "Editing a digit did not preview or preserve the caret");

    RECT track{};
    GetClientRect(app.dpi_track, &track);
    const auto x = static_cast<int>(std::lround(36 + (track.right - 72) * 0.66 * (2000 - 100) / (4000 - 100)));
    const auto point = MAKELPARAM(x, track.bottom - 24);
    SendMessageW(app.dpi_track, WM_LBUTTONDOWN, MK_LBUTTON, point);
    SendMessageW(app.dpi_track, WM_LBUTTONUP, 0, point);
    while (app.worker.joinable()) app.accept_result();
    check(app.applied_dpi_slot() == 2 && backend.sensor == 2000, "Clicking a marker without dragging did not preview");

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
}
}

int main() {
    try {
        check_photos();
        check_dpi_preview();
        check_dpi_recovery(true);
        check_dpi_recovery(false);
        check_tray_profile_selection(false);
        check_tray_profile_selection(true);
        check_native_controls();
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

        std::cout << "Editor read, draft, conflict, write and recovery transitions passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
