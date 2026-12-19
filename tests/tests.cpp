#include "lgh/core.hpp"
#include "lgh/editor.hpp"
#include "../src/acceptance_trial.hpp"
#include "openmouse_captures.hpp"
#include <algorithm>
#include <deque>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <random>
#ifdef _WIN32
#include "lgh/windows.hpp"
#endif

using namespace lgh;
namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
/** 只清理当前测试进程独占创建的目录，允许两种构建并行运行。 */
struct TestDirectory {
    const std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("lgh-tests-" + std::to_string(std::random_device{}()));
    TestDirectory() { check(std::filesystem::create_directory(path), "Cannot reserve test directory"); }
    ~TestDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        if (error) std::cerr << "Test directory cleanup failed: " << error.message() << '\n';
    }
};
const std::filesystem::path& test_directory() {
    static const TestDirectory directory;
    return directory.path;
}
template<class F> void rejects(F&& f, Errc expected = Errc::invalid) {
    try { f(); } catch (const Error& e) { check(e.code == expected, "Wrong error code"); return; }
    throw std::runtime_error("Expected rejection");
}
// 人工构造的脱敏样本：采用实机描述符和字段布局，不包含设备 ID、配置名称或原始用户数据。
Snapshot sample(unsigned length = 255, std::uint8_t profiles = 5) {
    Snapshot s;
    s.identity = {"G502 X LIGHTSPEED", {1,2,3,4}, {0x40,0x9f,0xc0,0x98,0,0}, Bytes(16, 0x12)};
    s.caps.descriptor = {1,3,1,profiles,std::min<std::uint8_t>(2, profiles),11,16,static_cast<std::uint8_t>(length >> 8),static_cast<std::uint8_t>(length),10,4,0,0,0,0,0};
    s.caps.dpi_values = {100,25600}; s.caps.dpi_step = 50; s.caps.rate_mask = 0x8b;
    s.mode = 1; s.active_sector = 1; s.dpi_index = 0; s.rate_ms = 1; s.current_dpi = 800;
    s.protocol_version = {4,2}; s.feature_indices = {{0x2201,7},{0x8100,9}};
    Bytes directory(length, 0xff);
    for (unsigned i = 0; i < profiles; ++i) {
        directory[4*i] = 0; directory[4*i+1] = static_cast<std::uint8_t>(i+1);
        directory[4*i+2] = static_cast<std::uint8_t>(i < 2); directory[4*i+3] = 0;
    }
    directory[4 * profiles + 2] = 0; directory[4 * profiles + 3] = 0; seal(directory); s.sectors[0] = directory;
    for (unsigned sector = 1; sector <= profiles; ++sector) {
        Bytes bytes(length);
        for (unsigned i = 0; i < length; ++i) bytes[i] = static_cast<std::uint8_t>((i * 37 + sector) & 255);
        bytes[0] = 1; bytes[1] = 0; bytes[2] = 1;
        for (unsigned i = 0; i < 5; ++i) {
            auto value = (i + 1) * 800; bytes[3+2*i] = static_cast<std::uint8_t>(value); bytes[4+2*i] = static_cast<std::uint8_t>(value >> 8);
        }
        const Bytes left{0x80,1,0,1}; std::copy(left.begin(), left.end(), bytes.begin()+32);
        const Bytes opaque{0,7,0,0x91}; std::copy(opaque.begin(), opaque.end(), bytes.begin()+52);
        seal(bytes); s.sectors[static_cast<std::uint16_t>(sector)] = bytes;
    }
    return s;
}

/** 在合成快照中复现公开扇区的字段。只保留格式、PID 和测试涉及的字节，来源见 THIRD_PARTY_NOTICES.md。 */
Snapshot model_sample(std::uint16_t pid, std::uint8_t format, std::uint8_t buttons,
                      unsigned length = 255, std::uint8_t profiles = 5) {
    auto s = sample(length, profiles);
    s.identity.model_id = {static_cast<std::uint8_t>(pid >> 8), static_cast<std::uint8_t>(pid), 0, 0, 0, 0};
    s.connection = mouse_model(pid) ? Connection::wired : Connection::wireless;
    const auto* model = mouse_model(s.identity);
    check(model != nullptr, "Fixture PID missing from the model table");
    s.identity.name = model->name;
    s.caps.descriptor[1] = format;
    s.caps.descriptor[5] = buttons;
    return s;
}

void check_rate_only_patch(const Snapshot& s, std::uint16_t sector = 1) {
    auto expected = s.sectors.at(sector);
    check(expected[0] == 1, "Fixture should start at 1000 Hz");
    expected[0] = 2;
    seal(expected);
    Patch patch;
    patch.sector = sector;
    patch.rate_hz = 500;
    check(apply_patch(s, patch) == expected, "Rate edit changed bytes outside the interval and CRC");
}

/** 将公开的接收器配置页接入完整快照。目录前缀之后用 FF 补齐并计算测试 CRC，
 * 停用的 2–5 页沿用合成数据。实机配置页的 CRC 直接取自捕获。 */
Snapshot superlight_capture() {
    auto s = sample();
    s.identity.name = "PRO X Wireless";
    s.identity.model_id = {0x40, 0x93, 0xc0, 0x94, 0, 0};
    s.connection = Connection::wireless;
    s.caps.descriptor = openmouse::superlight_descriptor;
    auto& directory = s.sectors.at(0);
    directory.assign(255, 0xff);
    std::copy(openmouse::superlight_directory_prefix.begin(), openmouse::superlight_directory_prefix.end(),
              directory.begin());
    seal(directory);
    s.sectors.at(1) = openmouse::superlight_profile;
    return s;
}
struct FakeTransport : Transport {
    Bytes sent;
    std::deque<Bytes> responses;
    std::function<void(const Bytes&)> on_send;
    unsigned sends = 0;
    bool input_prepared=false;
    void prepare_receive() override { input_prepared=true; }
    void send(std::span<const std::uint8_t> data, Clock::time_point, const std::atomic_bool&) override {
        check(input_prepared,"HID request sent before receive was prepared"); input_prepared=false;
        sent.assign(data.begin(), data.end()); ++sends;
        if (on_send) on_send(sent);
    }
    Bytes receive(Clock::time_point, const std::atomic_bool& stop) override {
        if (stop) throw Error(Errc::cancelled, "cancelled");
        if (responses.empty()) throw Error(Errc::timeout, "timeout");
        auto reply = responses.front(); responses.pop_front(); return reply;
    }
    Bytes response() const { auto r = sent; r[4] = 42; return r; }
    void discard_input() override { responses.clear(); }
};
using Test = std::pair<const char*, std::function<void()>>;
struct FakeDevice : Device {
    Snapshot state = sample();
    unsigned reads=0, writes=0, activations=0, reconnects=0, checks=0;
    std::vector<std::string> events;
    std::function<void(FakeDevice&)> on_read, on_activate;
    std::function<void(FakeDevice&,std::uint16_t,const Bytes&)> on_write;
    std::function<bool(unsigned)> conflict;
    bool reconnect_fails=false;
    Snapshot read() override {
        ++reads; events.push_back("read"); if(on_read) on_read(*this); return state;
    }
    void write_sector(std::uint16_t sector,const Bytes& data) override {
        ++writes; events.push_back("write");
        if(on_write) on_write(*this,sector,data); else state.sectors.at(sector)=data;
    }
    void write_profile_directory(const Bytes& data) override { write_sector(0, data); }
    void activate(std::uint16_t sector,std::optional<std::uint8_t> index) override {
        ++activations; events.push_back("activate");
        if(on_activate) on_activate(*this);
        state.mode=1; state.active_sector=static_cast<std::uint8_t>(sector);
        if(index) state.dpi_index=*index;
        state.rate_ms=state.sectors.at(sector)[0];
        auto offset=3+2*state.dpi_index;
        state.current_dpi=static_cast<std::uint16_t>(state.sectors.at(sector)[static_cast<std::size_t>(offset)] |
                             (state.sectors.at(sector)[static_cast<std::size_t>(offset+1)]<<8));
    }
    bool conflicts_running() override { events.push_back("process-check"); return conflict ? conflict(++checks) : (++checks,false); }
    void reconnect() override {
        ++reconnects; events.push_back("reconnect");
        if(reconnect_fails) throw Error(Errc::disconnected,"disconnected");
    }
};
struct FakeBackup : BackupStore {
    unsigned calls=0;
    bool fail=false;
    Snapshot saved;
    std::function<void()> on_backup;
    std::filesystem::path persist(const Snapshot& s) override {
        ++calls; if(fail) throw Error(Errc::backup,"disk full"); saved=s;
        if(on_backup) on_backup();
        return "synthetic.lghbackup";
    }
};
Evidence evidence(const Snapshot& s) {
    Evidence e{s,s,{1,2,3,4,5,6,7,8,9,10},{{ActionKind::key,6,3}},true};
    e.wired.connection=Connection::wired; e.second.connection=Connection::wireless; return e;
}
Patch rate_patch() { Patch p; p.sector=1; p.rate_hz=500; return p; }
void service_tests(std::vector<Test>& tests) {
    tests.push_back({"save backup precedes write readback precedes activation", [] {
        FakeDevice d; FakeBackup b; ConfigService service(d,b); auto base=d.state;
        b.on_backup=[&] { d.events.push_back("backup"); };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::success && r.verified_snapshot==d.state && b.calls==1 && b.saved==base && d.writes==1 && d.activations==1,"Save result");
        auto backup=std::find(d.events.begin(),d.events.end(),"backup");
        auto write=std::find(d.events.begin(),d.events.end(),"write");
        auto activate=std::find(d.events.begin(),d.events.end(),"activate");
        check(backup<write && write+1<activate && *(write+1)=="read","Transaction ordering");
        for(unsigned i=0;i<=5;++i) if(i!=1) check(d.state.sectors.at(static_cast<std::uint16_t>(i))==base.sectors.at(static_cast<std::uint16_t>(i)),"Untargeted sector changed");
    }});
    tests.push_back({"save no-op has zero backup write and activation", [] {
        FakeDevice d; FakeBackup b; ConfigService service(d,b); auto p=rate_patch(); p.rate_hz=1000;
        check(service.save(d.state,p,evidence(d.state)).state==SaveState::unchanged,"No-op result");
        check(b.calls==0 && d.writes==0 && d.activations==0,"No-op touched storage");
    }});
    tests.push_back({"backup failure prevents first device mutation", [] {
        FakeDevice d; FakeBackup b; b.fail=true; ConfigService service(d,b);
        rejects([&] { service.save(d.state,rate_patch(),evidence(d.state)); },Errc::backup);
        check(d.writes==0 && d.activations==0,"Backup failure wrote device");
    }});
    tests.push_back({"external change before save blocks writes", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; d.state.sectors[2][100]^=1; seal(d.state.sectors[2]);
        ConfigService service(d,b);
        rejects([&] { service.save(base,rate_patch(),evidence(base)); },Errc::conflict);
        check(d.writes==0 && b.calls==0,"Conflict wrote device");
    }});
    tests.push_back({"external change during backup blocks writes", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        b.on_backup=[&] { d.state.dpi_index=1; };
        rejects([&] { service.save(base,rate_patch(),evidence(base)); },Errc::conflict);
        check(d.writes==0,"Change during backup ignored");
    }});
    tests.push_back({"conflicting process before save and during backup", [] {
        for(unsigned block:{1u,2u}) {
            FakeDevice d; FakeBackup b; ConfigService service(d,b);
            d.conflict=[=](unsigned n) { return n==block; };
            rejects([&] { service.save(d.state,rate_patch(),evidence(d.state)); },Errc::conflict);
            check(d.writes==0 && d.activations==0,"Conflict process wrote device");
        }
    }});
    tests.push_back({"onboard mode requires explicit consent", [] {
        FakeDevice d; FakeBackup b; d.state.mode=2; d.state.active_sector=0; ConfigService service(d,b); auto base=d.state;
        rejects([&] { service.save(base,rate_patch(),evidence(base)); });
        check(d.writes==0,"Mode consent bypass");
        check(service.save(base,rate_patch(),evidence(base),true).state==SaveState::success,"Mode consent failed");
    }});
    tests.push_back({"partial write is uncertain and never retried", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_write=[](FakeDevice& dev,std::uint16_t sector,const Bytes& data) {
            dev.state.sectors[sector][0]=data[0]; throw Error(Errc::timeout,"timeout");
        };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::uncertain && d.writes==1 && d.activations==0 && d.reconnects==1,"Partial write handling");
    }});
    tests.push_back({"write timeout with intact original is failed", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_write=[](FakeDevice&,std::uint16_t,const Bytes&) { throw Error(Errc::timeout,"timeout"); };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::failed && d.writes==1 && d.activations==0,"Original state handling");
    }});
    tests.push_back({"lost commit response distinguishes persistence from activation", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_write=[](FakeDevice& dev,std::uint16_t sector,const Bytes& data) {
            dev.state.sectors[sector]=data; throw Error(Errc::timeout,"lost commit reply");
        };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::persisted_activation_failed && d.writes==1 && d.activations==0,"Lost commit response");
    }});
    tests.push_back({"disconnect after write remains uncertain", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b); d.reconnect_fails=true;
        d.on_write=[](FakeDevice&,std::uint16_t,const Bytes&) { throw Error(Errc::disconnected,"unplugged"); };
        check(service.save(base,rate_patch(),evidence(base)).state==SaveState::uncertain,"Disconnect result");
        check(d.writes==1 && d.activations==0,"Disconnect retry");
    }});
    tests.push_back({"readback mismatch skips activation", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_read=[](FakeDevice& dev) { if(dev.reads==3) { dev.state.sectors[1][140]^=1; seal(dev.state.sectors[1]); } };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::uncertain && d.activations==0,"Readback mismatch accepted");
    }});
    tests.push_back({"readback timeout reconnects without replaying write", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_read=[](FakeDevice& dev) { if(dev.reads==3) throw Error(Errc::timeout,"timeout"); };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::persisted_activation_failed && d.reconnects==1 && d.writes==1 && d.activations==0,"Readback timeout");
    }});
    tests.push_back({"activation failure preserves persistence result", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        d.on_activate=[](FakeDevice&) { throw Error(Errc::protocol,"activation rejected"); };
        auto r=service.save(base,rate_patch(),evidence(base));
        check(r.state==SaveState::persisted_activation_failed && d.writes==1 && d.activations==1,"Activation failure");
    }});
    tests.push_back({"unverified physical slot or exact action is blocked", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b); auto e=evidence(base);
        auto p=rate_patch(); p.buttons[1]={ActionKind::key,6,3}; e.verified_buttons.clear();
        rejects([&] { service.save(base,p,e); },Errc::unsupported);
        e=evidence(base); p.buttons[1].modifiers=4;
        rejects([&] { service.save(base,p,e); },Errc::unsupported);
        e=evidence(base); e.physical_layout_verified=false;
        rejects([&] { service.save(base,rate_patch(),e); },Errc::unsupported);
        check(d.writes==0 && d.reads==0,"Evidence gate performed I/O");
    }});
    tests.push_back({"save current DPI selection verifies runtime", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b);
        auto r=service.save(base,rate_patch(),evidence(base),false,2);
        check(r.state==SaveState::success && d.state.dpi_index==2 && d.state.current_dpi==2400,"Runtime DPI");
    }});
    tests.push_back({"restore backs up current bytes then restores original sector", [] {
        FakeDevice d; FakeBackup b; auto original=d.state; d.state.sectors[1]=apply_patch(d.state,rate_patch());
        auto base=d.state; ConfigService service(d,b);
        auto r=service.restore(base,original,evidence(original),1);
        check(r.state==SaveState::success && d.state.sectors==original.sectors && b.saved==base,"Restore pipeline");
    }});
    tests.push_back({"restore rejects another device CRC and missing left button", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; ConfigService service(d,b); auto other=base;
        other.identity.unit_id[0]=9; rejects([&] { service.restore(base,other,evidence(base),1); });
        other=base; other.sectors[1][100]^=1; rejects([&] { service.restore(base,other,evidence(base),1); },Errc::unsupported);
        other=base; other.sectors[1][32]=0xff; seal(other.sectors[1]);
        rejects([&] { service.restore(base,other,evidence(base),1); });
        check(d.writes==0,"Invalid backup restored");
    }});
    tests.push_back({"explicit restore repairs partially written sector with invalid CRC", [] {
        FakeDevice d; FakeBackup b; auto original=d.state;
        d.state.sectors[1][0]=8; auto damaged=d.state; ConfigService service(d,b);
        rejects([&] { service.save(damaged,rate_patch(),evidence(original)); },Errc::unsupported);
        auto r=service.restore(damaged,original,evidence(original),1);
        check(r.state==SaveState::success && d.state.sectors==original.sectors && b.saved==damaged,"Damaged sector recovery");
    }});
}

#include "protocol_faults.inc"
#include "config_reliability.inc"
#include "transaction_faults.inc"

/**
 * 只在显式指定本机样本时执行。真实快照和验收文件仅用作输入，备份和设备均在内存中。
 * 在每个启用页只改一次回报率，检查完整目录及各页后，再从该次备份还原。
 */
void replay_capture(const Evidence& proof, const std::filesystem::path& path) {
    const auto original = read_snapshot(path);
    proof.validate_for(original);
    const auto profiles = enabled_profiles(original);
    const auto rates = supported_rates(original.caps);
    for (const auto sector : profiles) {
        const auto settings = profile_settings(original, sector);
        const auto rate = std::find_if(rates.begin(), rates.end(), [&](unsigned hz) { return hz != settings.rate_hz; });
        check(rate != rates.end(), "Replay requires an alternative report rate");
        auto expected = original.sectors;
        expected.at(sector)[0] = static_cast<std::uint8_t>(1000 / *rate);
        seal(expected.at(sector));
        FakeDevice device;
        FakeBackup backups;
        ConfigService service(device, backups);
        device.state = original;
        Patch patch;
        patch.sector = sector;
        patch.rate_hz = *rate;
        const auto save = service.save(original, patch, proof, true, settings.dpi.default_index);
        check(save.state == SaveState::success && save.verified_snapshot == device.state &&
              backups.saved == original && device.state.sectors == expected, "Replay changed unrelated data");
        const auto backup = backups.saved;
        const auto restored = service.restore(*save.verified_snapshot, backup, proof, sector);
        check(restored.state == SaveState::success && restored.verified_snapshot == device.state &&
              backups.saved == *save.verified_snapshot && device.state.sectors == original.sectors &&
              device.writes == 2 && device.activations == 2, "Replay failed to restore the exact original pages");
    }
    std::cout << "PASS offline capture with " << profiles.size() << " enabled profiles\n";
}
}
int main(int argc, char** argv) {
    if (argc > 1) {
        try {
            check(argc >= 4 && std::string_view(argv[1]) == "--replay",
                  "Usage: lgh_tests --replay <first-capture> <snapshot> [snapshot ...]");
            const std::filesystem::path first = argv[2];
            const auto proof = read_evidence(first, {}, first.parent_path() / "validation.txt");
            for (int i = 3; i < argc; ++i) replay_capture(proof, argv[i]);
            return 0;
        } catch (const std::exception& e) {
            std::cerr << "FAIL offline capture: " << e.what() << '\n';
            return 1;
        }
    }
    std::vector<Test> tests{
        {"CRC standard vector and corruption", [] {
            check(crc16(Bytes{'1','2','3','4','5','6','7','8','9'}) == 0x29b1, "CRC vector");
            auto b = sample().sectors.at(1); check(valid_crc(b), "CRC seal");
            b[100] ^= 1; check(!valid_crc(b), "CRC corruption");
        }},
        {"HID++ matches device feature function and software ID", [] {
            FakeTransport t;
            t.on_send = [&](const Bytes&) {
                auto wrong_device = t.response(); wrong_device[1] = 2; t.responses.push_back(wrong_device);
                auto notification = t.response(); notification[3] &= 0xf0; t.responses.push_back(notification);
                auto wrong_feature = t.response(); ++wrong_feature[2]; t.responses.push_back(wrong_feature);
                t.responses.push_back(t.response());
            };
            Protocol p(t, 1); auto r = p.call(7,2); check(r[0] == 42 && t.sends == 1, "Response match");
        }},
        {"HID++ matched error and unrelated error", [] {
            FakeTransport t;
            t.on_send = [&](const Bytes& request) {
                Bytes error{0x11,2,0xff,request[2],request[3],2,0};
                t.responses.push_back(error); error[1] = 1; t.responses.push_back(error);
            };
            Protocol p(t,1); rejects([&] { p.call(7,2); }, Errc::protocol);
        }},
        {"HID++ timeout never retries", [] {
            FakeTransport t; Protocol p(t,1); rejects([&] { p.call(7,2); }, Errc::timeout);
            check(t.sends == 1, "Unexpected retry");
        }},
        {"HID++ cancellation before send", [] {
            FakeTransport t; Protocol p(t,1); std::atomic_bool stop{true};
            rejects([&] { p.call(7,2,{},std::chrono::milliseconds(10),&stop); }, Errc::cancelled);
            check(t.sends == 0, "Cancelled request sent");
        }},
        {"HID++ cancellation while waiting", [] {
            FakeTransport t; Protocol p(t,1); std::atomic_bool stop{false};
            t.on_send = [&](const Bytes&) { stop = true; };
            rejects([&] { p.call(7,2,{},std::chrono::milliseconds(10),&stop); }, Errc::cancelled);
        }},
        {"HID++ stale response software ID is rejected", [] {
            FakeTransport t; Protocol p(t,1); Bytes old;
            t.on_send = [&](const Bytes&) { t.responses.push_back(t.response()); old = t.response(); };
            p.call(7,2);
            t.on_send = [&](const Bytes&) { t.responses.push_back(old); t.responses.push_back(t.response()); };
            check(p.call(7,2)[0] == 42 && t.responses.empty(), "Stale reply accepted");
        }},
        {"HID++ truncated long report", [] {
            FakeTransport t; Protocol p(t,1);
            t.on_send = [&](const Bytes&) { auto r=t.response(); r.resize(8); t.responses.push_back(r); };
            rejects([&] { p.call(7,2); },Errc::protocol);
        }},
        {"HID++ short reports and dynamic feature discovery", [] {
            FakeTransport t; Protocol p(t,1);
            t.on_send = [&](const Bytes&) { auto r=t.response(); r[0]=0x10; r.resize(7); t.responses.push_back(r); };
            check(p.feature(0x8100) == 42, "Dynamic feature");
            check(t.sent[4] == 0x81 && t.sent[5] == 0, "Feature byte order");
        }},
        {"255 and 256 byte layouts and directory", [] {
            auto a=sample(), b=sample(256); validate_snapshot(a); validate_snapshot(b);
            check(enabled_profiles(a) == std::vector<std::uint16_t>({1,2}), "Directory enabled profiles");
        }},
        {"SUPERLIGHT receiver capture reproduces the owner's DPI write and original sector", [] {
            auto s = superlight_capture();
            const auto geometry = layout(s);
            check(geometry.sector_size == 255 && geometry.profiles == 5 && geometry.buttons == 5 &&
                  enabled_profiles(s) == std::vector<std::uint16_t>{1}, "Unexpected SUPERLIGHT layout");
            const auto settings = profile_settings(s, 1);
            check(settings.dpi == DpiPatch{{800, 0, 0, 0, 0}, 0, 0} && settings.rate_hz == 1000,
                  "SUPERLIGHT captured DPI or rate differs");
            Patch patch;
            patch.sector = 1;
            patch.dpi = settings.dpi;
            patch.dpi->values[0] = 2550;
            auto expected = openmouse::superlight_profile;
            // 机主对比所有扇区后报告的四个变化字节，包括独立的实机 CRC。
            expected[3] = 0xf6; expected[4] = 0x09;
            expected[253] = 0xbb; expected[254] = 0x5f;
            s.sectors.at(1) = apply_patch(s, patch);
            check(s.sectors.at(1) == expected, "SUPERLIGHT 2550 DPI edit differs from hardware");
            patch.dpi = settings.dpi;
            s.sectors.at(1) = apply_patch(s, patch);
            check(s.sectors.at(1) == openmouse::superlight_profile, "SUPERLIGHT 800 DPI restore differs");
            patch.dpi->values[0] = 1600;
            s.sectors.at(1) = apply_patch(s, patch);
            check(profile_settings(s, 1).dpi == *patch.dpi, "SUPERLIGHT 1600 DPI edit did not round-trip");
        }},
        {"SUPERLIGHT PID cannot override an unsupported live descriptor", [] {
            const auto base = superlight_capture();
            FakeDevice device;
            device.state = base;
            device.state.caps.descriptor[1] = 7;
            rejects([&] { profile_settings(device.state, 1); }, Errc::unsupported);
            rejects([&] { apply_patch(device.state, rate_patch()); }, Errc::unsupported);
            // 草稿保留格式 4，但保存前重读同一 PID 得到格式 7，写入事务必须停在备份之前。
            FakeBackup backups;
            ConfigService service(device, backups);
            rejects([&] { service.save(base, rate_patch(), evidence(base)); }, Errc::conflict);
            check(backups.calls == 0 && device.writes == 0 && device.activations == 0,
                  "SUPERLIGHT descriptor mismatch reached device mutation");
        }},
        {"G102 LIGHTSYNC capture preserves all other bytes across DPI and rate edits", [] {
            auto s = sample(255, 1);
            s.identity.name = "G102 LIGHTSYNC";
            s.identity.model_id = {0xc0, 0x92, 0, 0, 0, 0};
            s.connection = Connection::wired;
            s.mode = 2;
            s.active_sector = 0;
            s.caps.descriptor = openmouse::g102_descriptor;
            s.caps.dpi_values = {50, 8000};
            s.sectors = {{0, openmouse::g102_directory}, {1, openmouse::g102_profile}};
            const auto geometry = layout(s);
            check(geometry.sector_size == 255 && geometry.profiles == 1 && geometry.buttons == 6 &&
                  enabled_profiles(s) == std::vector<std::uint16_t>{1}, "Unexpected G102 layout");
            const auto settings = profile_settings(s, 1);
            check(settings.dpi == DpiPatch{{50, 2000, 1600, 0, 0}, 1, 1} && settings.rate_hz == 1000,
                  "G102 captured DPI or rate differs");
            check(settings.buttons.size() == 6 && !settings.buttons[5], "G102 parameterized DPI binding lost");
            for (std::uint16_t i = 0; i < 5; ++i)
                check(settings.buttons[i] == Action{ActionKind::mouse, static_cast<std::uint16_t>(i + 1)},
                      "G102 captured mouse binding differs");

            Patch dpi;
            dpi.sector = 1;
            dpi.dpi = settings.dpi;
            dpi.dpi->values[1] = 1000;
            auto expected = openmouse::g102_profile;
            // 两个编辑页的 CRC 独立从原始配置页计算；整页对比同时覆盖配置名和带参数的第六键。
            expected[5] = 0xe8; expected[6] = 0x03;
            expected[253] = 0x93; expected[254] = 0xd6;
            s.sectors.at(1) = apply_patch(s, dpi);
            check(s.sectors.at(1) == expected && profile_settings(s, 1).dpi == *dpi.dpi, "G102 DPI edit differs");
            dpi.dpi = settings.dpi;
            s.sectors.at(1) = apply_patch(s, dpi);
            check(s.sectors.at(1) == openmouse::g102_profile, "G102 DPI restore differs");

            auto rate = rate_patch();
            expected = openmouse::g102_profile;
            expected[0] = 2; expected[253] = 0x52; expected[254] = 0x4e;
            s.sectors.at(1) = apply_patch(s, rate);
            check(s.sectors.at(1) == expected && profile_settings(s, 1).rate_hz == 500, "G102 rate edit differs");
            rate.rate_hz = settings.rate_hz;
            check(apply_patch(s, rate) == openmouse::g102_profile, "G102 rate restore differs");
        }},
        {"G502 HERO preserves parameterized actions at both sector lengths", [] {
            for (auto length : {255u, 256u}) {
                auto s = model_sample(0xc08b, 2, 11, length);
                auto& page = s.sectors.at(1);
                const Bytes shift{0x90, 0x07, 0xff, 0xff}; // 配置 1 的普通层槽位 5。
                std::copy(shift.begin(), shift.end(), page.begin() + 52);
                seal(page);
                check(!profile_settings(s, 1).buttons.at(5), "Unknown HERO action parameters became editable");
                check_rate_only_patch(s);
            }
        }},
        {"Proteus Core preserves bytes 209 through 229 on both sides of a binding edit", [] {
            for (bool after : {false, true}) {
                auto s = model_sample(0xc07d, 1, 11, 256, 3);
                auto& page = s.sectors.at(1);
                std::fill(page.begin() + 209, page.begin() + 230, after ? 0 : 0xff);
                page[219] = 0xff; // 写后两段变为 00，中间的字节仍为 FF。
                const Bytes before_binding{0x80, 2, 0, 0x0c}, after_binding{0x80, 1, 0, 0x20};
                const auto& original = after ? after_binding : before_binding;
                std::copy(original.begin(), original.end(), page.begin() + 52);
                seal(page);
                Patch patch;
                patch.sector = 1;
                patch.buttons[5] = after ? Action{ActionKind::key, 0x0c} : Action{ActionKind::mouse, 6};
                auto expected = page;
                const auto& replacement = after ? before_binding : after_binding;
                std::copy(replacement.begin(), replacement.end(), expected.begin() + 52);
                seal(expected);
                check(apply_patch(s, patch) == expected, "Core binding edit changed an unrelated byte");
            }
        }},
        {"G PRO Wireless accepts erased disabled slots and protects the left click in slot one", [] {
            auto s = model_sample(0x4079, 3, 8);
            for (std::uint16_t slot = 3; slot <= 5; ++slot) s.sectors.at(slot).assign(255, 0xff);
            auto& page = s.sectors.at(1);
            const Bytes swapped{0x80, 1, 0, 2, 0x80, 1, 0, 1};
            std::copy(swapped.begin(), swapped.end(), page.begin() + 32);
            seal(page);
            validate_snapshot(s);
            check(enabled_profiles(s) == std::vector<std::uint16_t>{1, 2}, "Erased slots became enabled");
            const auto buttons = profile_settings(s, 1).buttons;
            check(buttons.at(0) == Action{ActionKind::mouse, 2} && buttons.at(1) == Action{ActionKind::mouse, 1},
                  "Swapped mouse buttons decoded incorrectly");
            check_rate_only_patch(s);
            Patch patch;
            patch.sector = 1;
            patch.buttons[1] = {ActionKind::disabled};
            rejects([&] { apply_patch(s, patch); });
            set_profile_enabled(s, 3, true);
            rejects([&] { validate_snapshot(s); }, Errc::unsupported);
        }},
        {"G604 preserves macro references and parameterized actions across 16 slots", [] {
            auto s = model_sample(0x4085, 3, 16);
            auto& page = s.sectors.at(1);
            // 配置 1 的槽位 6–12 指向宏扇区 6；最后三个槽位包含设备私有参数。
            const Bytes tail{0,6,0,0, 0,6,0,0x22, 0,6,0,0x38, 0,6,0,0x4e, 0,6,0,0x70,
                             0,6,0,0x86, 0,6,0,0x9c, 0x90,0x10,0xff,0, 0x90,0x11,0xff,0, 0x90,0,0xff,0};
            std::copy(tail.begin(), tail.end(), page.begin() + 56);
            seal(page);
            const auto buttons = profile_settings(s, 1).buttons;
            check(buttons.size() == 16 && std::none_of(buttons.begin() + 6, buttons.end(),
                  [](const auto& binding) { return binding.has_value(); }), "G604 opaque slots became editable");
            check_rate_only_patch(s);

            // 配置 5 槽位 3 使用已知动作编号 7，但 FF 00 参数无法按原样编码。
            auto& fifth = s.sectors.at(5);
            const Bytes shift{0x90, 7, 0xff, 0};
            std::copy(shift.begin(), shift.end(), fifth.begin() + 44);
            seal(fifth);
            set_profile_enabled(s, 5, true);
            check(!profile_settings(s, 5).buttons.at(3), "G604 noncanonical DPI Shift became editable");
            check_rate_only_patch(s, 5);
        }},
        {"G502 X and G903 HERO preserve the fourth directory byte on a profile toggle", [] {
            for (auto pid : std::array<std::uint16_t, 2>{0xc099, 0x4087}) {
                auto s = model_sample(pid, 4, pid == 0xc099 ? 11 : 12);
                auto& dir = s.sectors.at(0);
                for (unsigned offset = 3; offset < 20; offset += 4) dir[offset] = 0xff;
                dir[6] = pid == 0xc099 ? 1 : 0;
                seal(dir);
                const auto original = s.sectors;
                const bool enable = !dir[6];
                auto expected = original;
                expected.at(0)[6] = enable ? 1 : 0;
                seal(expected.at(0));
                set_profile_enabled(s, 2, enable);
                validate_snapshot(s);
                const auto profiles = enabled_profiles(s);
                check((std::find(profiles.begin(), profiles.end(), 2) != profiles.end()) == enable &&
                      s.sectors == expected, "Toggle changed bytes outside the flag and CRC");
                set_profile_enabled(s, 2, !enable);
                check(s.sectors == original, "Toggling back did not restore every directory byte");
            }
        }},
        {"a single-slot receiver mouse edits profile one and rejects deletion or a second slot", [] {
            auto s = model_sample(0x4074, 3, 6, 255, 1);
            check(enabled_profiles(s) == std::vector<std::uint16_t>{1} && profile_settings(s, 1).buttons.size() == 6,
                  "Single-profile layout did not decode");
            check_rate_only_patch(s);
            rejects([&] { set_profile_enabled(s, 2, true); });
            FakeDevice device;
            device.state = s;
            FakeBackup backups;
            ConfigService service(device, backups);
            Evidence proof{s, s, {}, {}, true};
            rejects([&] { service.change_profile(s, proof, 1, {}); });
            rejects([&] { service.change_profile(s, proof, 2, 1); });
            check(!device.writes && !backups.calls && device.state == s, "Out-of-range profile change reached storage");
        }},
        {"Mouse models match HID++ identity and accept their onboard formats", [] {
            struct ModelCase { std::uint16_t usb, wireless; std::uint8_t format; };
            const ModelCase models[]{{0xc07d,0,1}, {0xc332,0,2}, {0xc08b,0,2}, {0xc08d,0x407f,3},
                {0xc099,0,4}, {0xc098,0x409f,3}, {0xc095,0x4099,5}, {0xc09e,0x40b2,5},
                {0xc094,0x4093,4}, {0xc088,0x4079,3}, {0xc087,0x4070,3}, {0xc091,0x4087,4}, {0xc092,0,4},
                {0,0x4074,3}, {0,0x4085,3}};
            for (const auto [usb, wireless, format] : models) {
                auto s = sample();
                s.identity.name = "Firmware device name";
                s.identity.model_id = {static_cast<std::uint8_t>(wireless >> 8), static_cast<std::uint8_t>(wireless),
                    static_cast<std::uint8_t>(usb >> 8), static_cast<std::uint8_t>(usb), 0, 0};
                s.connection = usb ? Connection::wired : Connection::wireless;
                s.caps.descriptor[1] = format;
                const auto model = mouse_model(s.identity);
                check(model && model->usb_pid == usb && model->wireless_pid == wireless, "Model ID mismatch");
                check(usb ? mouse_model(usb) == model : !mouse_model(0), "Invalid direct USB lookup");
                auto proof = evidence(s);
                proof.wired.connection = s.connection;
                proof.second.connection = wireless ? Connection::wireless : Connection::wired;
                if (wireless) proof.second.identity.name = "Receiver-side name";
                proof.validate_for(s);
                check(valid_crc(apply_patch(s, rate_patch())), "Could not patch a supported layout");
                proof.second.connection = wireless ? Connection::wired : Connection::wireless;
                rejects([&] { proof.validate_for(s); }, Errc::unsupported);
            }
            auto unrelated = sample();
            unrelated.identity.model_id = {0x12, 0x34, 0xab, 0xcd, 0, 0};
            check(!link_support(unrelated.identity), "Non-Logitech PIDs should not unlock");
            rejects([&] { validate_snapshot(unrelated); }, Errc::unsupported);
            unrelated.identity.model_id = {0xc5, 0x39, 0, 0, 0, 0};
            check(!link_support(unrelated.identity), "Receiver-only dongle PID without 0x40xx should not unlock");
            rejects([&] { validate_snapshot(unrelated); }, Errc::unsupported);
            unrelated.identity.model_id = {0x40, 0x9f, 0xc0, 0x95, 0, 0};
            check(!link_support(unrelated.identity), "Conflicting known PIDs must stay rejected");
            rejects([&] { validate_snapshot(unrelated); }, Errc::unsupported);

            for (auto ids : {Bytes{0x41,0x02,0,0,0,0}, Bytes{0xc0,0x90,0x12,0x34,0,0},
                             Bytes{0xc0,0x90,0xc0,0x93,0,0}, Bytes{0x40,0x86,0xc0,0x8b,0,0}}) {
                unrelated.identity.model_id = ids;
                check(!mouse_model(unrelated.identity) && !link_support(unrelated.identity),
                      "Mixed or conflicting PID sets must not inherit write access");
            }

            // 未收录但符合罗技 PID 与 0x8100 格式 1-5 约束的新鼠标，按链路能力开放兼容并区分单/双模要求。
            auto unlisted_wired = sample();
            unlisted_wired.identity.name = "USB Gaming Mouse";
            unlisted_wired.identity.model_id = {0xc0, 0x7e, 0, 0, 0, 0};
            unlisted_wired.connection = Connection::wired;
            check(!mouse_model(unlisted_wired.identity) &&
                  link_support(unlisted_wired.identity) == LinkSupport::wired_only,
                  "Unlisted 0xc0xx PID should resolve as wired-only");
            validate_snapshot(unlisted_wired);
            unlisted_wired.connection = Connection::wireless;
            rejects([&] { validate_snapshot(unlisted_wired); }, Errc::unsupported);

            auto unlisted_receiver = sample();
            unlisted_receiver.identity.name = "Wireless Receiver Mouse";
            unlisted_receiver.identity.model_id = {0x40, 0x6c, 0, 0, 0, 0};
            unlisted_receiver.connection = Connection::wireless;
            check(!mouse_model(unlisted_receiver.identity) &&
                  link_support(unlisted_receiver.identity) == LinkSupport::receiver_only,
                  "Unlisted 0x40xx PID should resolve as receiver-only");
            validate_snapshot(unlisted_receiver);
            unlisted_receiver.connection = Connection::wired;
            rejects([&] { validate_snapshot(unlisted_receiver); }, Errc::unsupported);

            auto unlisted_dual = sample();
            unlisted_dual.identity.model_id = {0x40, 0x86, 0xc0, 0x90, 0, 0};
            check(link_support(unlisted_dual.identity) == LinkSupport::wired_and_receiver,
                  "Unlisted dual-PID mouse should require both wired and wireless links");
            validate_snapshot(unlisted_dual);
            unlisted_dual.connection = Connection::wired;
            validate_snapshot(unlisted_dual);

            auto dual_proof = evidence(unlisted_dual);
            dual_proof.second.connection = Connection::wired;
            rejects([&] { dual_proof.validate_for(unlisted_dual); }, Errc::unsupported);
            unlisted_dual.caps.descriptor[1] = 7;
            rejects([&] { validate_snapshot(unlisted_dual); }, Errc::unsupported);
            unlisted_dual.caps.descriptor[1] = 6;
            rejects([&] { validate_snapshot(unlisted_dual); }, Errc::unsupported);
        }},
        {"unknown format bad CRC bad directory missing sector", [] {
            auto s=sample(); s.caps.descriptor[1]=9; rejects([&] { validate_snapshot(s); },Errc::unsupported);
            s=sample(); s.sectors[1][4]^=1; rejects([&] { validate_snapshot(s); },Errc::unsupported);
            s=sample(); s.sectors[0][1]=8; seal(s.sectors[0]); rejects([&] { validate_snapshot(s); },Errc::unsupported);
            s=sample(); s.sectors.erase(2); rejects([&] { validate_snapshot(s); });
        }},
        {"DPI patch preserves all non-target bytes", [] {
            auto s=sample(); Patch p; p.sector=1; p.dpi=DpiPatch{{100,150,3500,0,25600},2,1};
            auto b=apply_patch(s,p); check(b[7] == 0xac && b[8] == 0x0d, "DPI little endian");
            check(b[1]==2 && b[2]==1 && valid_crc(b), "DPI references and CRC");
            for (std::size_t i=13; i<b.size()-2; ++i) check(b[i]==s.sectors[1][i], "Untargeted bytes changed");
        }},
        {"DPI bounds step deletion references and discrete capability", [] {
            auto s=sample(); Patch p; p.sector=1; p.dpi=DpiPatch{{100,150,3500,0,25600},2,1};
            p.dpi->values[0]=125; rejects([&] { apply_patch(s,p); });
            p.dpi->values[0]=100; p.dpi->values[2]=0; rejects([&] { apply_patch(s,p); });
            p.dpi->values[2]=25700; rejects([&] { apply_patch(s,p); });
            p.dpi->values[2]=3500; s.caps.dpi_step=0; rejects([&] { apply_patch(s,p); });
        }},
        {"DPI edits preserve the unused Shift byte when the capability is absent", [] {
            auto s = sample();
            s.caps.descriptor[9] = 2;
            s.sectors.at(1)[2] = 0xff;
            seal(s.sectors.at(1));
            Patch p; p.sector = 1;
            p.dpi = profile_settings(s, 1).dpi;
            p.dpi->values[0] = 850;
            const auto changed = apply_patch(s, p);
            check(changed[2] == 0xff && valid_crc(changed), "DPI edit changed the reserved Shift byte");
            p.dpi->shift_index = 0;
            rejects([&] { apply_patch(s, p); });
        }},
        {"report rate capability mask and exact milliseconds", [] {
            auto s=sample(); Patch p; p.sector=1;
            for (unsigned hz : {125,250,500,1000}) { p.rate_hz=hz; check(apply_patch(s,p)[0]==1000/hz,"Rate conversion"); }
            p.rate_hz=333; rejects([&] { apply_patch(s,p); });
            p.rate_hz=200; rejects([&] { apply_patch(s,p); });
            p.rate_hz=0; rejects([&] { apply_patch(s,p); });
        }},
        {"native bindings keyboard modifiers media mouse special disable", [] {
            auto s=sample(); Patch p; p.sector=1;
            p.buttons={{1,{ActionKind::key,6,3}},{2,{ActionKind::media,0xe9}},{3,{ActionKind::mouse,9}},
                       {4,{ActionKind::special,7}},{6,{ActionKind::disabled}}};
            auto b=apply_patch(s,p);
            check(Bytes(b.begin()+36,b.begin()+40)==Bytes({0x80,2,3,6}), "Shortcut encoding");
            check(Bytes(b.begin()+40,b.begin()+44)==Bytes({0x80,3,0,0xe9}), "Media big endian");
            check(Bytes(b.begin()+44,b.begin()+48)==Bytes({0x80,1,1,0}), "Mouse mask big endian");
            check(b[48]==0x90 && b[49]==7 && b[56]==0xff, "Device action and disable");
            for (std::size_t i=96; i<b.size()-2; ++i) check(b[i]==s.sectors[1][i], "Alternate/reserved area changed");
            for (std::size_t i=52; i<56; ++i) check(b[i]==s.sectors[1][i], "Opaque reference changed");
        }},
        {"left button and unsupported binding targets protected", [] {
            auto s=sample(); Patch p; p.sector=1;
            p.buttons[0]={ActionKind::disabled}; rejects([&] { apply_patch(s,p); });
            p.buttons.clear(); p.buttons[11]={ActionKind::disabled}; rejects([&] { apply_patch(s,p); });
            p.buttons.clear(); p.buttons[1]={ActionKind::special,11}; rejects([&] { apply_patch(s,p); });
            p.buttons.clear(); p.sector=3; rejects([&] { apply_patch(s,p); });
        }},
        {"unsupported existing binding is opaque", [] {
            check(describe_binding(Bytes{0,7,0,0x91})=="existing binding (unsupported for editing)", "Opaque binding");
            auto s=sample(); Patch p; p.sector=1; check(apply_patch(s,p)==s.sectors[1], "No-op changed bytes");
        }},
        {"snapshot round trip exclusive creation and corruption", [] {
            auto path=test_directory()/"roundtrip.lghsnap";
            auto s=sample(); write_snapshot(path,s,false); check(read_snapshot(path)==s,"Snapshot round trip");
            rejects([&] { write_snapshot(path,s); },Errc::backup);
            { std::fstream file(path,std::ios::binary|std::ios::in|std::ios::out); file.put('X'); }
            rejects([&] { read_snapshot(path); });
            std::filesystem::remove(path);
        }},
        {"concurrent exclusive snapshot writers leave exactly one complete winner", [] {
            const auto path = test_directory() / "shared.lghsnap";
            const auto a = sample(255), b = sample(256);
            auto save = [&](const Snapshot& snapshot) {
                try { write_snapshot(path, snapshot); return true; }
                catch (const Error& error) {
                    if (error.code != Errc::backup) throw;
                    return false;
                }
            };
            auto first = std::async(std::launch::async, save, std::cref(a));
            const bool second_won = save(b);
            check(first.get() != second_won && read_snapshot(path) == (second_won ? b : a),
                  "Concurrent snapshot writes overwrote or damaged a file");
        }},
        {"an intact file checksum cannot hide broken snapshot framing or a damaged inner page", [] {
            const auto path = test_directory() / "framing.lghsnap";
            const auto base = sample();
            write_snapshot(path, base);
            Bytes bytes;
            {
                std::ifstream input(path, std::ios::binary);
                bytes.assign(std::istreambuf_iterator<char>(input), {});
            }
            const auto rewrite = [&](Bytes data) {
                seal(data);
                std::ofstream output(path, std::ios::binary);
                output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                output.close();
                check(output.good(), "Cannot save corrupt test snapshot");
            };
            for (unsigned fault = 0; fault < 5; ++fault) {
                auto invalid = bytes;
                // v1 的每页先存两字节编号、两字节长度，文件最后两字节为外层 CRC。
                const auto last = bytes.size() - 2 - 255 - 4;
                switch (fault) {
                case 0: invalid[7] = 2; break;
                case 1: invalid[8] = 0xff; break;
                case 2: invalid[last + 1] = 1; break;
                case 3: invalid.resize(bytes.size() - 1); break;
                case 4: invalid.push_back(0); break;
                }
                rewrite(std::move(invalid));
                rejects([&] { read_snapshot(path); });
            }
            bytes[bytes.size() - 9] ^= 1;
            rewrite(bytes);
            auto damaged = read_snapshot(path);
            rejects([&] { validate_snapshot(damaged); }, Errc::unsupported);
            FakeDevice device;
            FakeBackup backups;
            rejects([&] { ConfigService(device, backups).restore(base, damaged, evidence(base), 1); }, Errc::unsupported);
            check(!device.reads && !device.writes && !backups.calls, "Invalid backup initiated a transaction");
        }},
        {"dual connection evidence verifies identity and geometry", [] {
            auto s=sample(); Evidence e{s,s,{},{},true}; e.wired.connection=Connection::wired;
            e.validate_for(s); e.wired.identity.unit_id[0]=8;
            rejects([&] { e.validate_for(s); },Errc::unsupported);
            e.wired=s; rejects([&] { e.validate_for(s); },Errc::unsupported);
        }}
    };
    service_tests(tests);
    protocol_fault_tests(tests);
    config_reliability_tests(tests);
    transaction_fault_tests(tests);
    tests.push_back({"255 byte memory read overlaps final block correctly", [] {
        auto bytes=sample().sectors.at(1); FakeTransport t; Protocol p(t,1); unsigned last=0;
        t.on_send=[&](const Bytes& request) {
            check(request[2]==9 && (request[3]>>4)==5 && be16(std::span(request).subspan(4),0)==1,"Memory read command");
            auto offset=be16(std::span(request).subspan(4),2); last=offset;
            check(static_cast<std::size_t>(offset)+16<=bytes.size(),"Read beyond sector");
            auto reply=t.response(); std::copy_n(bytes.begin()+offset,16,reply.begin()+4); t.responses.push_back(reply);
        };
        check(read_memory_sector(p,9,1,255)==bytes && t.sends==16 && last==239,"Final read block");
    }});
    tests.push_back({"255 byte memory write exact length padding and commit order", [] {
        auto bytes=sample().sectors.at(1); FakeTransport t; Protocol p(t,1); Bytes received;
        t.on_send=[&](const Bytes& r) {
            auto command=r[3]>>4;
            if(t.sends==1) check(command==6 && be16(std::span(r).subspan(4),4)==255,"Write start length");
            else if(t.sends<=17) { check(command==7,"Write chunk order"); received.insert(received.end(),r.begin()+4,r.end()); }
            else check(t.sends==18 && command==8,"Commit order");
            t.responses.push_back(t.response());
        };
        write_memory_sector(p,9,1,bytes);
        check(t.sends==18 && received.size()==256 && received[255]==0,"Final write padding");
        received.resize(255); check(received==bytes,"Write bytes");
    }});
    tests.push_back({"mid-chunk error stops write without commit or retry", [] {
        FakeTransport t; Protocol p(t,1);
        t.on_send=[&](const Bytes& r) {
            if(t.sends==4) t.responses.push_back(Bytes{0x11,1,0xff,r[2],r[3],2,0});
            else t.responses.push_back(t.response());
        };
        rejects([&] { write_memory_sector(p,9,1,sample().sectors.at(1)); },Errc::protocol);
        check(t.sends==4,"Write continued after chunk error");
    }});
    tests.push_back({"patch parser rejects duplicate fields extra tokens and unknown commands", [] {
        auto path=test_directory()/"patch.txt";
        auto write=[&](const char* text) { std::ofstream file(path); file<<text; };
        write("sector 1\nrate 500\nbutton 1 key 6 3\n");
        auto patch=read_patch(path); check(patch.sector==1 && patch.rate_hz==500 && patch.buttons.at(1).modifiers==3,"Patch parse");
        write("sector 1\nsector 2\n"); rejects([&] { read_patch(path); });
        write("sector 1 extra\n"); rejects([&] { read_patch(path); });
        write("sector 1\nmacro 20\n"); rejects([&] { read_patch(path); });
        write("sector -1\n"); rejects([&] { read_patch(path); });
        std::filesystem::remove(path);
    }});
    tests.push_back({"CLI DPI edits preserve a reserved Shift byte only on devices without Shift", [] {
        const auto path = test_directory() / "dpi-patch.txt";
        auto parse = [&](const char* shift) {
            std::ofstream(path) << "sector 1\ndpi 850 1600 2400 3200 4000 0 " << shift << '\n';
            return read_patch(path);
        };
        auto base = sample();
        const auto patch = parse("255");
        rejects([&] { apply_patch(base, patch); });
        base.caps.descriptor[9] = 2;
        rejects([&] { apply_patch(base, patch); });
        base.sectors.at(1)[2] = 0xff;
        seal(base.sectors.at(1));
        auto expected = base.sectors.at(1);
        expected[3] = 0x52; // 850 DPI = 0x0352，原值 800 DPI = 0x0320。
        seal(expected);
        check(apply_patch(base, patch) == expected, "CLI patch damaged the unused Shift field");
        rejects([&] { parse("256"); });
    }});
    tests.push_back({"numeric overflow in a patch is an invalid field", [] {
        const auto path = test_directory() / "overflow.txt";
        std::ofstream(path) << "sector " << std::string(400, '9');
        rejects([&] { read_patch(path); });
    }});
    tests.push_back({"file backup persists and reopens exact snapshot", [] {
        auto root=test_directory()/"backup";
        FileBackups store(root); auto s=sample(); auto path=store.persist(s);
        check(read_snapshot(path)==s,"File backup verification");
        std::filesystem::remove(path); std::filesystem::remove(root);
    }});
    tests.push_back({"interrupted protocol session requires reconnect", [] {
        FakeTransport t; Protocol p(t,1);
        rejects([&] { p.call(7,2); },Errc::timeout);
        rejects([&] { p.call(7,2); },Errc::disconnected);
        check(t.sends==1,"Timed-out session reused");
    }});
    tests.push_back({"transport disconnect is propagated without retry", [] {
        FakeTransport t; Protocol p(t,1);
        t.on_send=[](const Bytes&) { throw Error(Errc::disconnected,"unplugged"); };
        rejects([&] { p.call(7,2); },Errc::disconnected);
        check(t.sends==1,"Disconnected request retried");
    }});
    tests.push_back({"acceptance parser requires dual capture and physical confirmation", [] {
        auto root=test_directory()/"acceptance";
        std::filesystem::create_directories(root);
        auto s=sample(); auto wired=s; wired.connection=Connection::wired;
        write_snapshot(root/"wired",wired,false); write_snapshot(root/"wireless.lghsnap",s,false);
        auto write=[&](const char* text) { std::ofstream file(root/"acceptance"); file<<text; };
        write("layout-confirmed\nbutton 1\naction key 6 3\n");
        auto e=read_evidence(root/"wired",{},root/"acceptance");
        check(e.verified_buttons==std::vector<unsigned>({1}) && e.verified_actions==std::vector<Action>({{ActionKind::key,6,3}}),"Acceptance parse");
        write("layout-confirmed\nbutton 1\nnative-keyboard-confirmed\n");
        e=read_evidence(root/"wired",root/"wireless.lghsnap",root/"acceptance");
        check(e.native_keyboard_verified && e.verified_actions.empty(),"Keyboard format confirmation altered exact actions");
        write("layout-confirmed\nnative-keyboard-confirmed\nnative-keyboard-confirmed\n");
        rejects([&] { read_evidence(root/"wired",{},root/"acceptance"); });
        write("button 1\n"); rejects([&] { read_evidence(root/"wired",{},root/"acceptance"); },Errc::unsupported);
        auto hero = wired;
        hero.identity.model_id = {0xc0, 0x8b, 0, 0, 0, 0};
        hero.caps.descriptor[1] = 2;
        write_snapshot(root/"hero",hero,false);
        write_snapshot(root/"wired-repeat.lghsnap",hero,false);
        write("layout-confirmed\n");
        rejects([&] { read_evidence(root/"hero",root/"hero",root/"acceptance"); }, Errc::unsupported);
        e = read_evidence(root/"hero",{},root/"acceptance");
        check(e.second == hero, "Wired-only capture did not use the second USB snapshot");

        // 未收录双模鼠须遵循有线 + 无线双链路强校验，并允许不同链路下上报不同的传输名。
        const auto unlisted_dir = root / "unlisted";
        std::filesystem::create_directories(unlisted_dir);
        auto u_wired = wired;
        u_wired.identity.name = "USB Gaming Mouse";
        u_wired.identity.model_id = {0x40, 0x86, 0xc0, 0x90, 0, 0};
        u_wired.caps.descriptor[1] = 2;
        auto u_wireless = s;
        u_wireless.identity.name = "LIGHTSPEED Gaming Mouse";
        u_wireless.identity.model_id = u_wired.identity.model_id;
        u_wireless.caps.descriptor[1] = 2;
        rejects([&] { validate_captures(u_wired, u_wired); }, Errc::unsupported);
        validate_captures(u_wired, u_wireless);
        write_snapshot(unlisted_dir / "wired.lghsnap", u_wired, false);
        write_snapshot(unlisted_dir / "wireless.lghsnap", u_wireless, false);
        auto unlisted_evidence = read_evidence(unlisted_dir / "wired.lghsnap", {}, root / "acceptance");
        check(unlisted_evidence.second == u_wireless, "Unlisted dual-mode evidence did not accept wireless second capture");

        auto u_usb_only = u_wired;
        u_usb_only.identity.model_id = {0xc0, 0x7e, 0, 0, 0, 0};
        write_snapshot(unlisted_dir / "usb.lghsnap", u_usb_only, false);
        write_snapshot(unlisted_dir / "wired-repeat.lghsnap", u_usb_only, false);
        unlisted_evidence = read_evidence(unlisted_dir / "usb.lghsnap", {}, root / "acceptance");
        check(unlisted_evidence.second == u_usb_only, "Unlisted wired-only evidence did not accept repeated USB snapshot");

        std::filesystem::remove_all(unlisted_dir);
        for(const auto* name:{"wired","wireless.lghsnap","hero","wired-repeat.lghsnap","acceptance"}) std::filesystem::remove(root/name);
        std::filesystem::remove(root);
    }});
    tests.push_back({"combined patch changes only permitted fields and trailing CRC", [] {
        auto s=sample(); Patch p=rate_patch(); p.dpi=DpiPatch{{100,150,3500,0,25600},2,1}; p.buttons[1]={ActionKind::key,6,3};
        auto result=apply_patch(s,p);
        for(std::size_t i=0;i<result.size();++i) {
            bool permitted=i<=12 || (i>=36 && i<=39) || i>=result.size()-2;
            if(!permitted) check(result[i]==s.sectors[1][i],"Non-target byte changed");
        }
        check(valid_crc(result),"Combined patch CRC");
    }});
    tests.push_back({"DPI Shift binding requires mechanical capability", [] {
        auto s=sample(); s.caps.descriptor[9]=2; Patch p=rate_patch(); p.buttons[1]={ActionKind::special,7};
        rejects([&] { apply_patch(s,p); });
    }});
    tests.push_back({"file backup fails when destination is not a directory", [] {
        auto path=test_directory()/"backup-obstacle";
        { std::ofstream file(path); file<<"test"; }
        FileBackups backups(path); rejects([&] { backups.persist(sample()); },Errc::backup);
        std::filesystem::remove(path);
    }});
    tests.push_back({"firmware transport PID differs while version identity remains stable", [] {
        auto a=sample(), b=a;
        a.identity.firmware=Bytes(16,0); a.identity.firmware[8]=1; a.identity.firmware[9]=0x40; a.identity.firmware[10]=0x9f;
        b.identity.firmware=a.identity.firmware; b.identity.firmware[9]=0xc0; b.identity.firmware[10]=0x98;
        check(a!=b && same_storage(a,b),"Transport PID should not change firmware identity or raw snapshot equality");
        b.identity.firmware[4]=1; check(!same_storage(a,b),"Firmware version change ignored"); b.identity.firmware[4]=0;
        b.identity.firmware[11]=1; check(!same_storage(a,b),"Extra version change ignored"); b.identity.firmware[11]=0;
        b.identity.firmware[9]=0xab; check(!same_storage(a,b),"Unknown transport PID accepted");
        b.identity.firmware=a.identity.firmware; a.identity.firmware[0]=1; b.identity.firmware[0]=1;
        b.identity.firmware[9]=0xc0; b.identity.firmware[10]=0x98;
        check(!same_storage(a,b),"Non-main transport region was ignored");
    }});
    tests.push_back({"physical button metadata uses only feature discovery and read commands", [] {
        FakeTransport t; Protocol p(t,255);
        t.on_send=[&](const Bytes& request) {
            auto r=t.response();
            if(t.sends==1) {
                check(request[2]==0 && (request[3]>>4)==0 && request[4]==0x81 && request[5]==0x10,"Wrong feature discovery");
                r[4]=12;
            } else if(t.sends==2) { check(request[2]==12 && (request[3]>>4)==0,"Non-read command sent"); r[4]=11; }
            else { check(t.sends==3 && request[2]==12 && (request[3]>>4)==3,"Spy activation or map write sent");
                for(unsigned i=0;i<16;++i) r[4+i]=static_cast<std::uint8_t>(i+1);
            }
            t.responses.push_back(r);
        };
        auto info=read_button_info(p);
        check(info.feature==12 && info.count==11 && info.host_mapping.size()==11 && info.host_mapping.back()==11,"Button metadata");
    }});
    tests.push_back({"physical event decoder filters unrelated traffic and preserves raw bits", [] {
        Bytes r(20,0); r[0]=0x11; r[1]=255; r[2]=12; r[4]=4; r[5]=1;
        check(decode_button_event(r,255,12,11)==0x401,"Physical event byte order");
        r[1]=1; check(!decode_button_event(r,255,12,11),"Wrong device accepted"); r[1]=255;
        r[2]=13; check(!decode_button_event(r,255,12,11),"Wrong feature accepted"); r[2]=12;
        r[3]=1; check(!decode_button_event(r,255,12,11),"Response treated as event"); r[3]=0;
        r[4]=8; rejects([&] { decode_button_event(r,255,12,11); },Errc::unsupported);
        r[4]=0; r.resize(6); rejects([&] { decode_button_event(r,255,12,11); },Errc::protocol);
    }});
    tests.push_back({"guided right click arms reports before prompting and stops after every attempt", [] {
        enum class Input { click, silent, chord, cancelled, passive };
        for (auto count : {6, 11}) for (auto input : {Input::click, Input::silent, Input::chord, Input::cancelled, Input::passive}) {
            FakeTransport t;
            Protocol p(t, 1);
            const ButtonInfo info{10, static_cast<std::uint8_t>(count), {}};
            const bool active = input != Input::passive;
            bool reporting = !active; // 只读情形模拟设备已在发送通知。
            std::atomic_bool cancel{false};
            std::vector<unsigned> commands;
            t.on_send = [&](const Bytes& request) {
                check(request[1] == 1 && request[2] == info.feature, "Unexpected diagnostic request");
                auto fn = static_cast<unsigned>(request[3] >> 4);
                check(fn == 1 || fn == 2, "Unexpected button-report command");
                commands.push_back(fn);
                reporting = fn == 1;
                t.responses.push_back(t.response());
            };
            auto ready = [&] {
                if (input == Input::cancelled) cancel = true;
                if (!reporting || input == Input::silent) return;
                Bytes event(20);
                event[0] = 0x11; event[1] = 1; event[2] = info.feature;
                event[5] = input == Input::chord ? 3 : 2;
                t.responses.push_back(event);
                event[5] = 0;
                t.responses.push_back(event);
            };
            auto attempt = [&] { return p.observe_button(info, 1, active, ready, cancel); };
            if (input == Input::chord) rejects(attempt, Errc::conflict);
            else if (input == Input::cancelled) rejects(attempt, Errc::cancelled);
            else if (input == Input::silent) check(!attempt(), "Timeout produced an observation");
            else check(attempt() == 1, "No complete right button press/release after the prompt");
            check(commands == (active ? std::vector<unsigned>{1, 2} : std::vector<unsigned>{}),
                  "Wrong start/stop sequence");
        }
    }});
    tests.push_back({"consecutive observe_button calls reuse protocol across multiple steps", [] {
        FakeTransport t;
        Protocol p(t, 1);
        const ButtonInfo info{8, 6, {}};
        std::atomic_bool cancel{false};
        std::vector<unsigned> commands;
        t.on_send = [&](const Bytes& request) {
            commands.push_back(static_cast<unsigned>(request[3] >> 4));
            t.responses.push_back(t.response());
        };
        for (unsigned bit : {0u, 1u, 3u}) {
            auto ready = [&] {
                Bytes event(20);
                event[0] = 0x11; event[1] = 1; event[2] = info.feature;
                event[5] = static_cast<std::uint8_t>(1u << bit);
                t.responses.push_back(event);
                event[5] = 0;
                t.responses.push_back(event);
            };
            check(p.observe_button(info, 1, true, ready, cancel) == bit, "Unexpected bit on consecutive observation");
        }
        check(commands == std::vector<unsigned>{1, 2, 1, 2, 1, 2}, "Wrong start/stop sequence across steps");
    }});
    tests.push_back({"missing physical button feature remains unsupported", [] {
        FakeTransport t; Protocol p(t,255);
        t.on_send=[&](const Bytes&) { auto r=t.response(); r[4]=0; t.responses.push_back(r); };
        rejects([&] { read_button_info(p); },Errc::unsupported);
        check(t.sends==1,"Unsupported feature was probed further");
    }});
    tests.push_back({"single physical button requires complete unambiguous press release", [] {
        ButtonPressTracker t;
        check(!t.observe(0),"Empty release completed observation");
        check(!t.observe(0x10) && !t.observe(0x10),"Held button completed before release");
        check(t.observe(0)==4,"Press/release bit index");
        rejects([&] { t.observe(3); },Errc::conflict);
        check(!t.observe(1),"Press completed before release");
        rejects([&] { t.observe(2); },Errc::conflict);
    }});
#ifdef _WIN32
    tests.push_back({"Logitech wired mouse endpoints are distinguished from shared receivers", [] {
        check(mouse_usb_connection(0x046d, 0xc07d) == Connection::wired &&
              mouse_usb_connection(0x046d, 0xc099) == Connection::wired &&
              mouse_usb_connection(0x046d, 0xc09e) == Connection::wired &&
              mouse_usb_connection(0x046d, 0xc092) == Connection::wired, "Wired mouse endpoints were missed");
        check(mouse_usb_connection(0x046d, 0xc539) == Connection::wireless &&
              mouse_usb_connection(0x046d, 0xc547) == Connection::wireless, "LIGHTSPEED receivers were missed");
        check(!mouse_usb_connection(0x046d, 0x409f) && !mouse_usb_connection(0x1234, 0xc098),
              "An unrelated USB endpoint was recognized");
    }});
    tests.push_back({"HID short channel must belong to the same physical interface", [] {
        HidCollection selected{L"long",0x046d,0xc547,0xff00,2,20,20,L"receiver-A"};
        HidCollection same{L"short",0x046d,0xc547,0xff00,1,7,7,L"receiver-A"};
        auto other=same; other.path=L"other"; other.interface_id=L"receiver-B";
        auto found=find_short_collection(selected,{other,same});
        check(found && found->path==L"short","Wrong receiver channel paired");
        check(!find_short_collection(selected,{other}),"Different receiver channel accepted");
        auto duplicate=same; duplicate.path=L"duplicate";
        rejects([&] { find_short_collection(selected,{same,duplicate}); },Errc::unsupported);
        selected.interface_id.clear(); rejects([&] { find_short_collection(selected,{same}); },Errc::unsupported);
    }});
#endif
    tests.push_back({"receiver unknown-device response requires reconnect without retry", [] {
        FakeTransport t; Protocol p(t,1);
        t.on_send=[&](const Bytes& r) { t.responses.push_back(Bytes{0x10,1,0x8f,r[2],r[3],8,0}); };
        rejects([&] { p.call(0,1); },Errc::disconnected);
        rejects([&] { p.call(0,1); },Errc::disconnected);
        check(t.sends==1,"Receiver unavailability retried a request");
    }});
    tests.push_back({"explicit binding trial preserves normal-save proof gate", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; auto e=evidence(base); ConfigService service(d,b);
        Patch p; p.sector=1; p.buttons[9]={ActionKind::key,0x73};
        rejects([&] { service.save(base,p,e); },Errc::unsupported);
        auto result=service.trial_binding(base,1,9,p.buttons.at(9),e);
        check(result.state==SaveState::success && b.saved==base,"Trial did not use guarded transaction");
        check(e.verified_actions==std::vector<Action>({{ActionKind::key,6,3}}),"Trial fabricated verified capability");
        rejects([&] { service.save(d.state,p,e); },Errc::unsupported);
        rejects([&] { service.trial_binding(base,1,0,{ActionKind::disabled},e); },Errc::unsupported);
    }});
    tests.push_back({"native keyboard format acceptance does not unlock other action families", [] {
        FakeDevice d; FakeBackup b; auto base=d.state; auto e=evidence(base); ConfigService service(d,b);
        e.native_keyboard_verified=true;
        Patch p; p.sector=1; p.buttons[9]={ActionKind::key,4,0xff};
        check(service.save(base,p,e).state==SaveState::success,"Native key format capability ignored");
        auto fresh=d.state; p.buttons[9]={ActionKind::media,0xb5};
        rejects([&] { service.save(fresh,p,e); },Errc::unsupported);
        p.buttons[9]={ActionKind::key,0xa5}; rejects([&] { service.save(fresh,p,e); });
    }});
    tests.push_back({"native special binding roundtrip preserves zero parameters", [] {
        auto base=sample(); auto& raw=base.sectors.at(1);
        const std::array<std::uint8_t,4> native{0x90,3,0,0};
        check(describe_binding(native)=="device action 3","Native special action not recognized");
        check(describe_binding(Bytes{0x90,3,0xff,0xff})=="existing binding (unsupported for editing)","Unknown special parameters presented as a supported action");
        std::copy(native.begin(),native.end(),raw.begin()+68); seal(raw);
        Patch patch; patch.sector=1; patch.buttons[9]={ActionKind::special,3};
        check(apply_patch(base,patch)==raw,"Unchanged native special action changed its parameters");
        patch.buttons[9]={ActionKind::special,5}; auto changed=apply_patch(base,patch);
        check(changed[69]==5 && changed[70]==0 && changed[71]==0,"DPI cycle parameters differ from native binding format");
    }});
    tests.push_back({"high DPI save and switch verify G502 X sensor rounding", [] {
        FakeDevice device; FakeBackup backups; ConfigService service(device, backups);
        const auto base = device.state;
        const auto proof = evidence(base);
        Patch patch;
        patch.sector = 1;
        patch.dpi = profile_settings(base, 1).dpi;
        patch.dpi->values[1] = 15250;
        device.on_read = [](FakeDevice& d) {
            if (d.state.current_dpi == 15250) d.state.current_dpi = 15300;
        };
        const auto result = service.save(base, patch, proof, false, 1);
        check(result.state == SaveState::success && result.verified_snapshot &&
              result.verified_snapshot->current_dpi == 15300 && profile_settings(device.state, 1).dpi.values[1] == 15250,
              "Runtime rounding must verify without changing the stored request");
        const auto activations = device.activations;
        const auto selected = switch_onboard_runtime(device, device.state, proof, 1, 1);
        check(selected.current_dpi == 15300 && device.activations == activations,
              "An already active rounded DPI should not be reactivated");
        check(!runtime_dpi_matches(base, 12750, 12800) && !runtime_dpi_matches(base, 15250, 15200) &&
              !runtime_dpi_matches(base, 15250, 15400), "Unexpected readbacks should fail verification");
    }});
    tests.push_back({"tray switches saved DPI and profile without writing storage", [] {
        FakeDevice device;
        const auto base = device.state;
        const auto proof = evidence(base);
        auto active = switch_onboard_runtime(device, base, proof, 1, 3);
        check(active.dpi_index == 3 && active.current_dpi == 3200 && active.sectors == base.sectors,
              "DPI selection did not use the saved slot");
        active = switch_onboard_runtime(device, base, proof, 2, {});
        check(active.active_sector == 2 && active.dpi_index == 0 && device.writes == 0,
              "Profile selection should apply its default without writing storage");
        rejects([&] { switch_onboard_runtime(device, base, proof, 1, 1); }, Errc::conflict);
        device.state.mode = 2;
        const auto host = device.state;
        rejects([&] { switch_onboard_runtime(device, host, proof, 1, {}); });
        check(switch_onboard_runtime(device, host, proof, 1, {}, true).mode == 1, "Confirmed mode switch did not apply");
    }});
    tests.push_back({"profile creation publishes a verified clone and deletion switches away from the active slot", [] {
        FakeDevice device; FakeBackup backups; ConfigService service(device, backups);
        const auto base = device.state;
        const auto proof = evidence(base);
        std::vector<std::uint16_t> writes;
        device.on_write = [&](FakeDevice& d, std::uint16_t sector, const Bytes& bytes) {
            writes.push_back(sector);
            d.state.sectors.at(sector) = bytes;
        };
        const auto added = service.change_profile(base, proof, 3, 1);
        check(added.state == SaveState::success && added.verified_snapshot == device.state &&
              writes == std::vector<std::uint16_t>{3, 0} && backups.saved == base &&
              enabled_profiles(device.state) == std::vector<std::uint16_t>{1, 2, 3} &&
              device.state.sectors.at(3) == base.sectors.at(1) && device.activations == 0,
              "New profile did not publish a read-back clone");
        const auto before_delete = device.state;
        const auto deleted = service.change_profile(before_delete, proof, 1, {});
        check(deleted.state == SaveState::success && device.state.active_sector == 2 &&
              enabled_profiles(device.state) == std::vector<std::uint16_t>{2, 3} &&
              device.state.sectors.at(1) == base.sectors.at(1) && writes == std::vector<std::uint16_t>{3, 0, 0},
              "Deleting the active profile failed to preserve data or switch to the fallback");
        auto last = device.state;
        last.sectors.at(0)[10] = 0;
        seal(last.sectors.at(0));
        device.state = last;
        rejects([&] { service.change_profile(last, proof, 2, {}); });
        rejects([&] { service.change_profile(last, proof, 2, 2); });
    }});
    tests.push_back({"a profile copy failure leaves the directory untouched", [] {
        FakeDevice device; FakeBackup backups; ConfigService service(device, backups);
        const auto base = device.state;
        device.on_write = [](FakeDevice& d, std::uint16_t sector, const Bytes& bytes) {
            check(sector == 3, "Failed profile was published to the directory");
            d.state.sectors.at(sector) = bytes;
            throw Error(Errc::timeout, "Write response lost");
        };
        const auto result = service.change_profile(base, evidence(base), 3, 1);
        check(result.state == SaveState::failed && device.writes == 1 && device.reconnects == 1 &&
              device.state.sectors.at(0) == base.sectors.at(0) && backups.saved == base,
              "Failed clone should leave the directory untouched and retain a backup");
        check(result.inactive_profile_changed && result.detail.find("Disabled profile") != std::string::npos &&
              device.state.sectors.at(3) == base.sectors.at(1) && !result.verified_snapshot,
              "A committed disabled page must be distinguished from an untouched device");
    }});
    tests.push_back({"append a profile to a short directory with uninitialized sectors", [] {
        FakeDevice device; FakeBackup backups; ConfigService service(device, backups);
        auto& directory = device.state.sectors.at(0);
        std::fill(directory.begin() + 8, directory.end(), 0xff);
        seal(directory);
        device.state.sectors.at(3) = Bytes(255, 0);
        device.state.sectors.at(4) = Bytes(255, 0xff);
        const auto base = device.state;
        const auto proof = evidence(base);
        rejects([&] { service.change_profile(base, proof, 4, 1); });
        check(device.writes == 0, "A skipped directory entry caused writes");
        const auto added = service.change_profile(base, proof, 3, 1);
        check(added.state == SaveState::success && backups.saved == base &&
              enabled_profiles(device.state) == std::vector<std::uint16_t>{1, 2, 3} &&
              device.state.sectors.at(3) == base.sectors.at(1) &&
              device.state.sectors.at(4) == base.sectors.at(4), "Adding a profile did not preserve untouched slots");
        auto corrupt = device.state;
        corrupt.sectors.at(3) = Bytes(255, 0);
        rejects([&] { validate_snapshot(corrupt); }, Errc::unsupported);
    }});
    tests.push_back({"editor draft encodes only changed fields and preserves opaque bindings", [] {
        const auto snapshot = sample();
        const auto& raw = snapshot.sectors.at(1);
        EditorDraft draft(profile_settings(snapshot, 1));
        check(!draft.dirty() && !draft.original.buttons.at(5) && draft.original.buttons.at(0) == Action{ActionKind::mouse, 1},
              "Profile decoding misidentified a binding");
        draft.dpi.values[4] = snap_dpi(snapshot.caps, 4337);
        draft.rate_hz = supported_rates(snapshot.caps).at(2);
        draft.set_binding(9, Action{ActionKind::key, 6, 3});
        const auto changed = apply_patch(snapshot, draft.patch(1));
        check(draft.dirty() && draft.dpi.values[4] == 4350 && draft.rate_hz == 500 &&
            std::equal(raw.begin() + 96, raw.end() - 2, changed.begin() + 96) &&
            std::equal(raw.begin() + 52, raw.begin() + 56, changed.begin() + 52), "Draft corrupted preserved data");
        draft.set_binding(9, {});
        draft.dpi = draft.original.dpi;
        draft.rate_hz = draft.original.rate_hz;
        check(!draft.dirty() && apply_patch(snapshot, draft.patch(1)) == raw, "Reverting the draft changed storage");
    }});
    tests.push_back({"editor baseline compares runtime selection and full storage", [] {
        auto prior = sample(), current = prior;
        current.connection = Connection::wired;
        check(same_save_baseline(prior, current), "A compatible connection change invalidated the draft");
        current.dpi_index = 1;
        check(!same_save_baseline(prior, current), "A different runtime selection was accepted");
        current.dpi_index = prior.dpi_index;
        current.sectors.at(2)[17] ^= 1;
        check(!same_save_baseline(prior, current), "An external change to another profile was accepted");
    }});
    tests.push_back({"editor offers only valid single-profile CRC recovery", [] {
        auto snapshot = sample();
        check(!recoverable_sector(snapshot), "Healthy configuration was flagged as damaged");
        snapshot.sectors.at(2)[11] ^= 1;
        check(recoverable_sector(snapshot) == 2, "Recoverable profile was not identified");
        snapshot.sectors.at(1)[11] ^= 1;
        check(!recoverable_sector(snapshot), "Multiple corrupt sectors were considered recoverable");
    }});
    unsigned failed=0;
    for (const auto& [name,test] : tests) {
        try { test(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failed; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    }
    std::cout << tests.size()-failed << '/' << tests.size() << " passed\n";
    return failed ? 1 : 0;
}
