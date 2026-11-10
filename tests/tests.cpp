#include "lgh/core.hpp"
#include <algorithm>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>

using namespace lgh;
namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
template<class F> void rejects(F&& f, Errc expected = Errc::invalid) {
    try { f(); } catch (const Error& e) { check(e.code == expected, "Wrong error code"); return; }
    throw std::runtime_error("Expected rejection");
}
// 人工构造的脱敏样本：采用实机描述符和字段布局，不包含设备 ID、配置名称或原始用户数据。
Snapshot sample(unsigned length = 255) {
    Snapshot s;
    s.identity = {"G502 X LIGHTSPEED", {1,2,3,4}, {0x40,0x9f,0xc0,0x98,0,0}, Bytes(16, 0x12)};
    s.caps.descriptor = {1,3,1,5,2,11,16,static_cast<std::uint8_t>(length >> 8),static_cast<std::uint8_t>(length),10,4,0,0,0,0,0};
    s.caps.dpi_values = {100,25600}; s.caps.dpi_step = 50; s.caps.rate_mask = 0x8b;
    s.mode = 1; s.active_sector = 1; s.dpi_index = 0; s.rate_ms = 1; s.current_dpi = 800;
    s.protocol_version = {4,2}; s.feature_indices = {{0x2201,7},{0x8100,9}};
    Bytes directory(length, 0xff);
    for (unsigned i = 0; i < 5; ++i) {
        directory[4*i] = 0; directory[4*i+1] = static_cast<std::uint8_t>(i+1);
        directory[4*i+2] = static_cast<std::uint8_t>(i < 2); directory[4*i+3] = 0;
    }
    directory[22] = 0; directory[23] = 0; seal(directory); s.sectors[0] = directory;
    for (unsigned sector = 1; sector <= 5; ++sector) {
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
struct FakeTransport : Transport {
    Bytes sent;
    std::deque<Bytes> responses;
    std::function<void(const Bytes&)> on_send;
    unsigned sends = 0;
    void send(std::span<const std::uint8_t> data, Clock::time_point, const std::atomic_bool&) override {
        sent.assign(data.begin(), data.end()); ++sends;
        if (on_send) on_send(sent);
    }
    Bytes receive(Clock::time_point, const std::atomic_bool& stop) override {
        if (stop) throw Error(Errc::cancelled, "cancelled");
        if (responses.empty()) throw Error(Errc::timeout, "timeout");
        auto reply = responses.front(); responses.pop_front(); return reply;
    }
    Bytes response() const { auto r = sent; r[4] = 42; return r; }
};
using Test = std::pair<const char*, std::function<void()>>;
}
int main() {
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
            auto path=std::filesystem::temp_directory_path()/"lgh-tests-roundtrip.lghsnap";
            auto s=sample(); write_snapshot(path,s,false); check(read_snapshot(path)==s,"Snapshot round trip");
            rejects([&] { write_snapshot(path,s); },Errc::backup);
            { std::fstream file(path,std::ios::binary|std::ios::in|std::ios::out); file.put('X'); }
            rejects([&] { read_snapshot(path); });
            std::filesystem::remove(path);
        }},
        {"dual connection evidence verifies identity and geometry", [] {
            auto s=sample(); Evidence e{s,s,{},{}}; e.wired.connection=Connection::wired;
            e.validate_for(s); e.wired.identity.unit_id[0]=8;
            rejects([&] { e.validate_for(s); },Errc::unsupported);
            e.wired=s; rejects([&] { e.validate_for(s); },Errc::unsupported);
        }}
    };
    unsigned failed=0;
    for (const auto& [name,test] : tests) {
        try { test(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failed; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    }
    std::cout << tests.size()-failed << '/' << tests.size() << " passed\n";
    return failed ? 1 : 0;
}
