#include "../src/gui.hpp"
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
    s.caps = {{1, 3, 1, 1, 2, 11, 16, 0, 255, 10, 4, 0, 0, 0, 0, 0}, {100, 25600}, 50, 0x8b};
    auto& directory = s.sectors[0] = Bytes(255, 0xff);
    directory[0] = 0;
    directory[1] = directory[2] = 1;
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
    std::uint16_t sensor = 3500;
    std::vector<std::uint16_t> previews;
    std::optional<WriteRequest> last_write;
    std::optional<std::uint16_t> lose_preview_reply;
    Scan scan() override { throw std::runtime_error("Unexpected live scan"); }
    SaveResult write(const WriteRequest& request) override {
        last_write = request;
        auto saved = request.base.snapshot;
        check(sensor == saved.current_dpi, "Saving should end the runtime preview first");
        saved.sectors.at(request.patch.sector) = apply_patch(saved, request.patch);
        const auto settings = profile_settings(saved, request.patch.sector);
        saved.dpi_index = request.active_dpi.value_or(settings.dpi.default_index);
        sensor = saved.current_dpi = settings.dpi.values[saved.dpi_index];
        return {SaveState::success, "verified", "test.lghbackup", saved};
    }
    void preview_dpi(const ConnectedDevice&, std::uint16_t expected, std::uint16_t value,
                     std::optional<std::uint16_t> alternate) override {
        check(sensor == expected || sensor == alternate, "Preview did not carry forward the current device DPI");
        previews.push_back(value);
        sensor = value;
        if (value == lose_preview_reply) throw Error(Errc::timeout, "Lost the device reply");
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
    app.select_dpi(1, 1500, false);
    check(app.marker == 1 && app.applied_dpi_slot() == 3 && !app.preview_job,
          "Selecting a marker should highlight it before changing the sensor");
    app.select_dpi(1, 1750, true);
    app.select_dpi(1, 1850, true);
    app.accept_result();
    app.accept_result();
    check(backend.previews == std::vector<std::uint16_t>{1750, 1850} && backend.sensor == 1850 &&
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

    backend.lose_preview_reply = 1000;
    app.select_dpi(0, 1000, true);
    app.accept_result();
    check(!app.applied_dpi_slot(), "A lost preview reply should not mark the attempted DPI as applied");
    app.discard();
    app.accept_result(); // The checked restore is followed by a fresh read after the timeout.
    if (app.worker.joinable()) app.accept_result();
    check(backend.sensor == 1850 && !app.dirty(), "Discard should recover a preview whose reply was lost");
}
}

int main() {
    try {
        check_photos();
        check_dpi_preview();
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
