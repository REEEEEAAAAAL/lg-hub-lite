#include "../src/gui_backend.hpp"
#include "openmouse_captures.hpp"
#include <windows.h>
#include <algorithm>
#include <future>
#include <iostream>

using namespace lgh;
namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class F> void rejects(F&& f, Errc expected) {
    try { f(); }
    catch (const Error& e) {
        if (e.code == expected) return;
        throw;
    }
    throw std::runtime_error("Expected rejection");
}

// 独立的模拟路径还用于 HidDevice 的命名互斥量，避免并发运行不同构建时互相占用。
const HidCollection receiver{L"offline-" + std::to_wstring(GetCurrentProcessId()),
                             0x046d, 0xc547, 0xff00, 2, 20, 20, L"simulated"};

/** 接收器槽位 1。配置页取自公开 SUPERLIGHT 捕获，其余应答和设备身份均为模拟数据。 */
struct Mouse {
    std::uint8_t unit = 1, mode = 1, slot = 0, onboard = 9, sensor = 0, rate_ms = 1;
    std::uint16_t dpi = 800;
    unsigned blocks = 0, dpi_writes = 0;
    unsigned starts = 0, commits = 0, activations = 0;
    bool lose_commit_reply = false, fail_first_dpi_read = false;
    std::optional<Bytes> pending;
    std::function<void()> last_block, after_dpi;
    Bytes dpi_list{0, 0, 100, 0xe0, 50, 100, 0};
    Bytes directory = openmouse::superlight_directory_prefix;
    Bytes profile = openmouse::superlight_profile;

    Mouse() {
        directory.resize(255, 0xff);
        seal(directory);
    }
    Bytes reply(std::span<const std::uint8_t> request) {
        const auto feature = request[2];
        const auto function = request[3] >> 4;
        if (!feature && !function) {
            switch (be16(request, 4)) {
            case 3: return {3};
            case 5: return {5};
            case 0x2201: return {7};
            case 0x8060: return {8};
            case 0x8100: return {onboard};
            default: return {0};
            }
        }
        if (!feature && function == 1) return {4, 2, request[6]};
        if (feature == 3 && !function) return {1, unit, 2, 3, 4, 0, 0, 0x40, 0x93, 0xc0, 0x94};
        if (feature == 3 && function == 1) return {0, 'S', 'I', 'M', 1};
        if (feature == 5 && !function) return {3};
        if (feature == 5 && function == 1) return {'S', 'I', 'M'};
        if (feature == 7 && !function) return {1};
        if (feature == 7 && function == 1) return dpi_list;
        if (feature == 7 && function == 2) {
            if (fail_first_dpi_read) {
                fail_first_dpi_read = false;
                throw Error(Errc::disconnected, "Preflight sensor read interrupted");
            }
            return {sensor, static_cast<std::uint8_t>(dpi >> 8), static_cast<std::uint8_t>(dpi)};
        }
        if (feature == 7 && function == 3) {
            ++dpi_writes;
            dpi = be16(request, 5);
            if (after_dpi) after_dpi();
            return {};
        }
        if (feature == 8 && !function) return {0x8b};
        if (feature == 8 && function == 1) return {rate_ms};
        if (feature == onboard && !function) return openmouse::superlight_descriptor;
        if (feature == onboard && function == 2) return {mode};
        if (feature == onboard && function == 4) return {0, 1};
        if (feature == onboard && function == 11) return {slot};
        if (feature == onboard && function == 5) {
            ++blocks;
            const auto sector = be16(request, 4), offset = be16(request, 6);
            check(sector <= 5 && offset <= 239, "Out-of-bounds read");
            if (sector == 5 && offset == 239 && last_block) last_block();
            if (sector > 1) return Bytes(16, 0xff);
            const auto& page = sector ? profile : directory;
            return {page.begin() + offset, page.begin() + offset + 16};
        }
        // 模拟器只接受配置 1。提交时更新闪存，激活时才把回报率应用到传感器。
        if (feature == onboard && function == 6) {
            check(!pending && be16(request, 4) == 1 && !be16(request, 6) && be16(request, 8) == 255,
                  "Unexpected write start");
            ++starts;
            pending.emplace();
            return {};
        }
        if (feature == onboard && function == 7) {
            check(pending && pending->size() < 255, "Unexpected data block");
            pending->insert(pending->end(), request.begin() + 4, request.end());
            return {};
        }
        if (feature == onboard && function == 8) {
            check(pending && pending->size() == 256 && !pending->back(), "Incomplete commit");
            pending->pop_back();
            check(valid_crc(*pending), "Invalid committed CRC");
            profile = std::move(*pending);
            pending.reset();
            ++commits;
            if (lose_commit_reply) throw Error(Errc::timeout, "commit acknowledgement lost");
            return {};
        }
        if (feature == onboard && function == 1 && request[4] == 1) return {};
        if (feature == onboard && function == 3 && be16(request, 4) == 1) {
            ++activations;
            rate_ms = profile[0];
            return {};
        }
        throw std::runtime_error("Unexpected HID++ command");
    }
} mouse;

class OfflineTransport final : public Transport {
    Bytes response;
public:
    void prepare_receive() override {}
    void send(std::span<const std::uint8_t> request, Clock::time_point, const std::atomic_bool&) override {
        check(request.size() == 20 && request[0] == 0x11 && request[1] == 1, "Wrong HID++ target");
        response.assign(request.begin(), request.begin() + 4);
        const auto payload = mouse.reply(request);
        response.insert(response.end(), payload.begin(), payload.end());
        response.resize(20);
    }
    Bytes receive(Clock::time_point, const std::atomic_bool&) override { return std::move(response); }
    void discard_input() override { response.clear(); }
};

struct OfflineDevice final : HidDevice {
    OfflineDevice() : HidDevice(receiver, 1) {}
};
}

// 替代 Windows HID 及进程枚举，实际编辑器后端的重连也只会打开内存传输。
namespace lgh {
bool conflicting_tools_running() { return false; }
std::vector<HidCollection> enumerate_hid() { return {receiver}; }
std::unique_ptr<Transport> open_hid(const HidCollection& collection) {
    check(collection.path == receiver.path, "Unknown HID collection");
    return std::make_unique<OfflineTransport>();
}
std::optional<Connection> mouse_usb_connection(std::uint16_t vid, std::uint16_t pid) {
    check(vid == receiver.vid && pid == receiver.pid, "Unexpected receiver");
    return Connection::wireless;
}
}

int main() {
    try {
        {
            OfflineDevice owner;
            // Win32 互斥量允许持有线程再次进入，必须用另一个线程模拟并发调用方。
            std::async(std::launch::async, [] {
                rejects([] { OfflineDevice concurrent; }, Errc::conflict);
                HidDevice other_slot(receiver, 2);
            }).get();
        }
        std::async(std::launch::async, [] {
            OfflineDevice next;
            for (unsigned i = 0; i < 256; ++i) {
                next.reconnect();
                check(next.read().sectors.at(1) == mouse.profile, "Reconnect lost the profile");
            }
        }).get();
        std::cout << "PASS concurrent sessions isolate receiver slots and release ownership across 256 reconnects\n";
        OfflineDevice device;
        check(live_writes_enabled() == (LGH_ENABLE_DEVICE_WRITES != 0), "Unexpected build mode");
        for (std::uint8_t mode : std::array<std::uint8_t, 2>{1, 2}) {
            mouse.mode = mode;
            const auto base = device.read();
            validate_snapshot(base);
            const auto blocks = mouse.blocks;
            check(!device.read_profile_change(base), "Unchanged selection reported a change");
            ++mouse.unit;
            rejects([&] { device.read_profile_change(base); }, Errc::conflict);
            check(mouse.blocks == blocks, "Idle polling reread onboard memory");
        }
        std::cout << "PASS unchanged selection still checks receiver identity in onboard and host modes\n";

        for (auto change : {+[] { ++mouse.unit; }, +[] { ++mouse.slot; }, +[] { mouse.mode = 2; }, +[] { ++mouse.onboard; }}) {
            mouse = Mouse{};
            mouse.last_block = change;
            rejects([&] { device.read(); }, Errc::conflict);
            if (live_writes_enabled()) rejects([&] { device.activate(1, 0); }, Errc::invalid);
            device.reconnect();
            mouse.last_block = {};
            const auto fresh = device.read();
            check(fresh.identity.unit_id.at(0) == mouse.unit && fresh.dpi_index == mouse.slot &&
                  fresh.mode == mouse.mode && fresh.feature_indices.at(0x8100) == mouse.onboard, "Reused stale session");
        }
        mouse.profile[77] ^= 1;
        const auto damaged = device.read();
        check(damaged.sectors.at(1) == mouse.profile && !valid_crc(mouse.profile), "Damaged restore target lost");
        validate_snapshot(damaged, 1);
        rejects([&] { validate_snapshot(damaged); }, Errc::unsupported);
        device.read_diagnostic();
        if (live_writes_enabled()) rejects([&] { device.activate(1, 0); }, Errc::invalid);
        std::cout << "PASS mixed snapshots and stale activation rejected, damaged pages available for restore\n";

        mouse = Mouse{};
        mouse.last_block = [] { mouse.dpi = 1200; mouse.rate_ms = 2; };
        const auto changed = device.read();
        check(changed.current_dpi == 1200 && changed.rate_ms == 2, "Snapshot retained stale runtime values");
        std::cout << "PASS runtime verification sees sensor and rate changes during a long read\n";

        mouse = Mouse{};
        const auto base = device.read();
        mouse.sensor = 1;
        rejects([&] { device.read(); }, Errc::protocol);
        mouse.slot = 1;
        rejects([&] { device.read_profile_change(base); }, Errc::protocol);
        mouse.slot = 0;
        if (live_writes_enabled()) {
            rejects([&] { device.set_runtime_dpi(base, 800, 1200, false); }, Errc::protocol);
            check(!mouse.dpi_writes, "Wrong sensor readback permitted a write");
        }
        mouse.sensor = 0;
        for (auto dpi : {0, 0xe000, 0xffff}) {
            mouse.dpi = static_cast<std::uint16_t>(dpi);
            rejects([&] { device.read(); }, Errc::protocol);
        }
        std::cout << "PASS wrong sensor or invalid DPI cannot confirm a read or authorize a preview\n";

        // 离散值与单一范围均可解析。冲突的步长不能静默改写实际档位约束。
        mouse = Mouse{};
        mouse.dpi_list = {0, 1, 0x90, 3, 0x20, 6, 0x40};
        const auto discrete = device.read().caps;
        check(!discrete.dpi_step && discrete.dpi_values == std::vector<std::uint16_t>{400, 800, 1600},
              "Discrete sensor capability misread");
        check(base.caps.dpi_step == 50 && base.caps.dpi_values == std::vector<std::uint16_t>{100, 25600},
              "DPI range misread");
        for (const auto& list : {Bytes{0, 0, 100, 0xe0, 100, 0xe0, 50, 100, 0}, Bytes{0, 0, 100, 0xe0, 50},
                                 Bytes{0, 0xe0, 50, 100, 0}, Bytes{0, 0, 100, 0xe0, 0, 100, 0},
                                 Bytes{0, 0, 100, 0xe0, 50, 1, 0x90, 6, 0x40}, Bytes{0, 3, 0x20, 1, 0x90}}) {
            mouse.dpi_list = list;
            rejects([&] { device.read(); }, Errc::protocol);
        }
        std::cout << "PASS discrete and stepped DPI capabilities reject malformed ranges\n";

        mouse = Mouse{};
        if (live_writes_enabled()) {
            const std::atomic_bool running{false};
            // 上次观察的功能索引现在属于 0x8100，不能把开始报告命令发到板载配置功能。
            rejects([&] { device.observe_button({9, 5, {}}, 1, [] {}, running); }, Errc::unsupported);
            std::cout << "PASS stale button-report index cannot target onboard settings\n";

            mouse.dpi = 1600;
            check(!device.set_runtime_dpi(base, 1200, 800, true) && mouse.dpi == 1600 && !mouse.dpi_writes,
                  "Restore overwrote an external sensor change");
            std::cout << "PASS restoring a verified preview preserves external sensor changes\n";

            // 经过正式 GUI 后端重连。未确认的预览没有可信 expected，第二次发送会覆盖首次恢复的取整值。
            const auto backend = gui::make_live_backend();
            const gui::ConnectedDevice selected{receiver, 1, base};
            for (auto error : {Errc::timeout, Errc::disconnected, Errc::io, Errc::protocol}) {
                for (bool rounded : {true, false}) {
                    mouse = Mouse{};
                    mouse.dpi = 13025;
                    mouse.after_dpi = [=] {
                        if (mouse.dpi_writes != 1) return;
                        if (rounded) mouse.dpi = 825;
                        throw Error(error, "Restore reply lost");
                    };
                    auto restore = [&] { return backend->preview_dpi(selected, {}, 800, true); };
                    if (rounded) {
                        rejects(restore, error);
                        check(mouse.dpi == 825, "A rounded DPI restore was overwritten");
                    } else check(restore() == 800 && mouse.dpi == 800, "Exact restore should verify by readback");
                    check(mouse.dpi_writes == 1, "The editor repeated an unacknowledged restore command");
                }
            }
            mouse = Mouse{};
            mouse.dpi = 13025;
            mouse.after_dpi = [] { mouse.dpi = 825; };
            rejects([&] { backend->preview_dpi(selected, {}, 800, true); }, Errc::protocol);
            check(mouse.dpi_writes == 1 && mouse.dpi == 825, "A mismatched restore readback triggered a retry");
            // 第一次只读检查中断可以重连。新会话已发出恢复时，即使第二次断连也不能再换端点写入。
            for (bool lose_reply : {false, true}) {
                mouse = Mouse{};
                mouse.fail_first_dpi_read = true;
                mouse.dpi = 1200;
                if (lose_reply) mouse.after_dpi = [] { throw Error(Errc::disconnected, "Second disconnect"); };
                auto restore = [&] { return backend->preview_dpi(selected, 1200, 800, true); };
                if (lose_reply) rejects(restore, Errc::disconnected);
                else check(restore() == 800, "Read-only preflight did not recover");
                check(mouse.dpi_writes == 1 && mouse.dpi == 800, "Preflight recovery submitted more than once");
            }
            std::cout << "PASS the editor verifies lost DPI restores without repeating the command\n";

            mouse = Mouse{};
            mouse.after_dpi = [] {
                mouse.dpi = 13025;
                throw Error(Errc::timeout, "Device applied a different DPI before timing out");
            };
            rejects([&] { device.set_runtime_dpi(base, 800, 13000, false); }, Errc::timeout);
            mouse.after_dpi = {};
            auto restore = [&] { return device.set_runtime_dpi(base, {}, 800, true); };
            rejects(restore, Errc::disconnected);
            device.reconnect();
            mouse.profile[77] ^= 1;
            seal(mouse.profile);
            check(!restore() && mouse.dpi_writes == 1, "Unconfirmed preview overwrote a changed profile");
            mouse.profile = base.sectors.at(1);
            mouse.last_block = [] { mouse.dpi = 1200; };
            check(!restore() && mouse.dpi_writes == 1, "Unconfirmed preview overwrote an unstable sensor");
            mouse.last_block = {};
            mouse.dpi = 13025;
            check(restore() == 800 && mouse.dpi_writes == 2 && mouse.dpi == 800, "Unconfirmed preview not restored");
            check(restore() == 800 && mouse.dpi_writes == 2, "Restore was repeated unnecessarily");
            std::cout << "PASS lost preview reply requires reconnect, stable sensor and matching storage\n";

            for (auto change : {+[] { ++mouse.slot; }, +[] { ++mouse.unit; }}) {
                mouse = Mouse{};
                mouse.after_dpi = change;
                rejects([&] { device.set_runtime_dpi(base, 800, 1200, false); }, Errc::conflict);
                check(mouse.dpi_writes == 1, "Preview repeated after device selection changed");
            }
            std::cout << "PASS matching DPI on another profile or device cannot confirm a preview\n";

            mouse = Mouse{};
            struct MemoryBackup final : BackupStore {
                Snapshot saved;
                std::filesystem::path persist(const Snapshot& s) override { saved = s; return "offline"; }
            } backups;
            ConfigService service(device, backups);
            const auto original = device.read();
            Evidence proof{original, original, {}, {}, true};
            proof.wired.connection = Connection::wired;
            auto expected = original.sectors;
            expected.at(1)[0] = 2;
            seal(expected.at(1));
            Patch patch;
            patch.sector = 1;
            patch.rate_hz = 500;
            for (unsigned cycle = 1; cycle <= 64; ++cycle) {
                mouse.lose_commit_reply = cycle % 8 == 0;
                const auto saved = service.save(original, patch, proof);
                const auto before_restore = device.read();
                check(backups.saved == original && before_restore.sectors == expected, "Wrong page or backup");
                if (mouse.lose_commit_reply) {
                    check(saved.state == SaveState::persisted_activation_failed && !saved.verified_snapshot &&
                          before_restore.rate_ms == 1, "Lost acknowledgement caused activation or false success");
                } else {
                    check(saved.state == SaveState::success && saved.verified_snapshot == before_restore &&
                          before_restore.rate_ms == 2, "Live rate verification failed");
                }
                mouse.lose_commit_reply = false;
                const auto restored = service.restore(before_restore, original, proof, 1);
                check(restored.state == SaveState::success && restored.verified_snapshot == original &&
                      backups.saved == before_restore && mouse.starts == 2 * cycle && mouse.commits == 2 * cycle &&
                      mouse.activations == 2 * cycle - cycle / 8, "Save/restore replayed a write or lost state");
            }
            std::cout << "PASS 64 save and restore cycles over simulated HID++ with 8 lost commit replies\n";
        } else {
            rejects([&] { device.set_runtime_dpi(base, 800, 1200, false); }, Errc::unsupported);
            rejects([&] { device.activate(1, 0); }, Errc::unsupported);
            rejects([&] { device.write_sector(1, mouse.profile); }, Errc::unsupported);
            rejects([&] { device.write_profile_directory(mouse.directory); }, Errc::unsupported);
            rejects([&] { device.set_button_reports(1, true); }, Errc::unsupported);
            check(!mouse.dpi_writes, "Read-only build modified the sensor");
            std::cout << "PASS read-only build blocks DPI, activation, page, directory and button writes\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
