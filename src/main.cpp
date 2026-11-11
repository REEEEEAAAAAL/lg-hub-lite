#include "lgh/windows.hpp"
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <future>
#include <fstream>
#include <set>
#include <sstream>
#include <windows.h>

namespace {
void print(const lgh::Snapshot& s) {
    std::cout << "Device: " << s.identity.name << "\nConnection: "
              << (s.connection == lgh::Connection::wired ? "USB wired" : "LIGHTSPEED receiver")
              << "\nProtocol: " << unsigned(s.protocol_version[0]) << '.' << unsigned(s.protocol_version[1]) << '\n';
    for (auto [feature, index] : s.feature_indices)
        std::cout << "Feature 0x" << std::hex << feature << " -> 0x" << unsigned(index) << std::dec << (index ? "\n" : " (unsupported)\n");
    std::cout << "Firmware layers: " << s.identity.firmware.size() / 16 << '\n';
    for (std::size_t offset=0; offset+15<s.identity.firmware.size(); offset+=16) {
        const auto& f=s.identity.firmware;
        std::cout << "  layer " << offset/16 << " type=" << unsigned(f[offset]&15) << " version="
                  << std::hex << unsigned(f[offset+4]) << '.' << unsigned(f[offset+5])
                  << " build=" << lgh::be16(f,offset+6) << std::dec << '\n';
    }
    std::cout << "Memory descriptor:";
    for (auto b : s.caps.descriptor) std::cout << ' ' << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
    std::cout << std::dec << "\nDPI capabilities:";
    for (auto v : s.caps.dpi_values) std::cout << ' ' << v;
    std::cout << " step=" << s.caps.dpi_step << " current=" << s.current_dpi << "\nSupported report rates (Hz):";
    for (unsigned i = 1; i <= 8; ++i) if (s.caps.rate_mask & (1u << (i - 1))) std::cout << ' ' << 1000.0 / i;
    std::cout << "\nMode=" << unsigned(s.mode) << " active sector=" << unsigned(s.active_sector)
              << " DPI slot=" << unsigned(s.dpi_index) << " current rate(ms)=" << unsigned(s.rate_ms) << '\n';
    for (const auto& [sector, bytes] : s.sectors)
        std::cout << "Sector " << sector << ": " << bytes.size() << " bytes CRC=" << (lgh::valid_crc(bytes) ? "valid" : "INVALID") << '\n';
    try {
        lgh::validate_snapshot(s);
        const auto layout = lgh::layout(s);
        for (auto sector : lgh::enabled_profiles(s)) {
            const auto& bytes = s.sectors.at(sector);
            std::cout << "Profile sector " << sector << " DPI:";
            for (unsigned i = 0; i < 5; ++i) std::cout << ' ' << (bytes[3 + 2 * i] | (bytes[4 + 2 * i] << 8));
            std::cout << " default=" << unsigned(bytes[1]) << " shift=" << unsigned(bytes[2]) << '\n';
            for (unsigned i = 0; i < layout.buttons; ++i)
                std::cout << "  Protocol button slot " << i << ": " << lgh::describe_binding(std::span(bytes).subspan(32 + 4 * i, 4)) << '\n';
        }
        std::cout << "Known format. Hardware writes remain gated on dual-connection and physical-layout validation.\n";
    } catch (const lgh::Error& e) { std::cout << "Read-only format: " << e.what() << '\n'; }
}
unsigned number(const char* text) {
    std::string value(text); std::size_t end = 0;
    lgh::require(!value.empty() && value.find_first_not_of("0123456789") == std::string::npos, "Invalid numeric argument");
    auto result = std::stoul(value, &end, 10);
    lgh::require(end == value.size() && result <= 65535, "Invalid numeric argument");
    return static_cast<unsigned>(result);
}
void show_diff(const lgh::Snapshot& base, const lgh::Snapshot& target, std::uint16_t sector) {
    const auto& before = base.sectors.at(sector);
    const auto& after = target.sectors.at(sector);
    unsigned changed = 0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (before[i] == after[i]) continue;
        ++changed;
        std::cout << "sector " << sector << " offset " << i << ": " << unsigned(before[i]) << " -> " << unsigned(after[i]) << '\n';
    }
    std::cout << changed << " changed bytes (including CRC)\n";
}
}
int main(int argc, char** argv) {
    // 引导文案使用 UTF-8；独立控制台不继承 Codex 终端的代码页。
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    try {
        if (argc == 2 && std::string(argv[1]) == "enumerate") {
            const auto collections = lgh::enumerate_hid();
            for (std::size_t i = 0; i < collections.size(); ++i) {
                const auto& c = collections[i];
                std::cout << i << ": VID=0x" << std::hex << c.vid << " PID=0x" << c.pid
                          << " usage=0x" << c.usage_page << ':' << c.usage << std::dec
                          << " input=" << c.input_size << " output=" << c.output_size << '\n';
            }
            return 0;
        }
        if (argc >= 4 && argc <= 5 && std::string(argv[1]) == "diagnose") {
            auto collections = lgh::enumerate_hid();
            auto collection = number(argv[2]), index = number(argv[3]);
            lgh::require(collection < collections.size() && (index == 255 || (index >= 1 && index <= 6)), "Invalid collection/device index");
            lgh::HidDevice device(collections[collection], static_cast<std::uint8_t>(index));
            auto first = device.read();
            print(first);
            auto second = device.read();
            lgh::require(lgh::same_storage(first, second), "Repeated reads differ; no stable capture saved", lgh::Errc::conflict);
            if (argc == 5) { lgh::write_snapshot(argv[4], second); std::cout << "Stable capture saved (contains private device identity).\n"; }
            std::cout << "Read-only diagnosis complete; no settings changed.\n";
            return 0;
        }
        if ((argc==4 && std::string(argv[1])=="button-info") || (argc==5 && std::string(argv[1])=="observe-buttons")) {
            auto collections=lgh::enumerate_hid();
            auto collection=number(argv[2]), index=number(argv[3]);
            lgh::require(collection<collections.size() && (index==255 || (index>=1 && index<=6)),"Invalid collection/device index");
            lgh::HidDevice device(collections[collection],static_cast<std::uint8_t>(index));
            if(argc==5) device.observe_buttons(number(argv[4]));
            else {
                const auto info=device.button_info();
                std::cout << "0x8110 feature=" << unsigned(info.feature) << " count=" << unsigned(info.count) << " host map:";
                for(auto value:info.host_mapping) std::cout << ' ' << unsigned(value);
                std::cout << "\nRead-only metadata; physical/board-slot correspondence is unverified.\n";
            }
            return 0;
        }
        if((argc==5 || argc==6) && std::string(argv[1])=="verify-buttons") {
            SetConsoleTitleW(L"LG Hub Lite - 鼠标逐键核对（只读）");
            const std::filesystem::path log_path(argv[4]);
            lgh::require(!std::filesystem::exists(log_path),"Observation log already exists");
            auto collections=lgh::enumerate_hid(); auto collection=number(argv[2]), index=number(argv[3]);
            lgh::require(collection<collections.size() && (index==255 || (index>=1 && index<=6)),"Invalid collection/device index");
            lgh::HidDevice device(collections[collection],static_cast<std::uint8_t>(index));
            const auto info=device.button_info();
            const std::array<const char*,11> labels{"Left click","Right click","Wheel click","Thumb BACK (rear)",
                "Thumb FORWARD (middle)","DPI SHIFT (front protruding thumb button)","Wheel tilt LEFT","Wheel tilt RIGHT",
                "Volume UP (upper small button next to left click)","Volume DOWN (lower small button next to left click)",
                "Profile CYCLE (top button behind wheel)"};
            const std::array<const char*,11> chinese_labels{"鼠标左键","鼠标右键","滚轮向下按（中键点击）",
                "侧面后退键（拇指区域靠后的按键）","侧面前进键（拇指区域中间的按键）",
                "DPI Shift 键（拇指区域最靠前、向外突出的按键）","滚轮向左倾斜","滚轮向右倾斜",
                "音量增加键（左键左侧、靠近滚轮的上方小按键）","音量减少键（左键左侧、靠近滚轮的下方小按键）",
                "配置循环键（滚轮后方、鼠标顶部靠后的独立按键）"};
            std::set<unsigned> observed;
            std::map<std::string,unsigned> previous;
            if(argc==6) {
                std::ifstream old(argv[5]); lgh::require(old.good(),"Cannot read earlier observation log");
                std::string line; unsigned lines=0;
                const std::string prefix="OBSERVED spy-bit=";
                while(std::getline(old,line)) {
                    lgh::require(++lines<=128 && line.size()<=512,"Earlier observation log too large");
                    if(!line.starts_with(prefix)) continue;
                    auto marker=line.find(" physical=",prefix.size());
                    lgh::require(marker!=std::string::npos,"Malformed earlier observation");
                    const auto bit_text=line.substr(prefix.size(),marker-prefix.size());
                    auto bit=number(bit_text.c_str()); const auto label=line.substr(marker+10);
                    lgh::require(bit<info.count && std::any_of(labels.begin(),labels.end(),[&](const char* name){ return label==name; }) &&
                        observed.insert(bit).second && previous.emplace(label,bit).second,"Ambiguous earlier observation");
                }
                lgh::require(old.eof(),"Cannot finish reading earlier observations");
            }
            std::ofstream log(log_path);
            lgh::require(log.good(),"Cannot create observation log");
            log << "Passive physical-button observations; spy bits are not automatically onboard slots.\n";
            for(const auto& [label,bit]:previous) log << "OBSERVED spy-bit=" << bit << " physical=" << label << '\n';
            log << std::flush;
            std::cout << "鼠标逐键核对（只读，不修改鼠标配置）\n\n"
                      << "操作方法：\n  1. 看清本步提示，按键盘 Enter（回车键）开始。\n"
                      << "  2. 只按下提示的鼠标按键，按住约一秒，再松开。\n"
                      << "  3. 窗口显示记录成功后，再进行下一步。\n\n"
                      << "输入 1 再回车：跳过当前项；输入 2 再回车：结束本轮。\n"
                      << "每步最多等待 30 秒。鼠标按键保持原有功能。\n"
                      << "已保留之前记录的 " << previous.size() << " 项，将从未完成项继续。\n";
            unsigned completed=0;
            for(std::size_t step=0;step<labels.size();++step) {
                const auto* label=labels[step];
                if(previous.contains(label)) { ++completed; continue; }
                bool skip=false;
                for(;;) {
                    std::cout << "\n第 " << step+1 << "/11 步：" << chinese_labels[step]
                              << "\n准备好后按回车开始（1=跳过，2=结束）：" << std::flush;
                    std::string answer;
                    if(!std::getline(std::cin,answer) || answer=="2") { skip=true; break; }
                    if(answer=="1") { log << "UNOBSERVED " << label << '\n' << std::flush; break; }
                    if(!answer.empty()) continue;
                    std::cout << "现在请按下并松开：" << chinese_labels[step] << '\n' << std::flush;
                    try {
                        auto bit=device.observe_button(info,30);
                        if(!bit) { std::cout << "没有收到完整的按下和松开事件。可按回车重试，或输入 1 回车跳过。\n"; continue; }
                        if(!observed.insert(*bit).second) { std::cout << "收到的位索引已经属于其他按键，请确认提示后重试或跳过。\n"; continue; }
                        log << "OBSERVED spy-bit=" << *bit << " physical=" << label << '\n' << std::flush;
                        lgh::require(log.good(),"Cannot persist observation log");
                        std::cout << "记录成功，原始位索引：" << *bit << '\n'; ++completed; break;
                    } catch(const lgh::Error& e) {
                        if(e.code!=lgh::Errc::conflict) throw;
                        std::cout << "检测到同时按下多个键，或前一按键尚未松开。请松开所有按键，再重试。\n";
                    }
                }
                if(skip) break;
            }
            log << "END observed=" << completed << "/11; onboard-slot acceptance remains separate.\n" << std::flush;
            lgh::require(log.good(),"Cannot finalize observation log");
            std::cout << "\n本轮已记录 " << completed << "/11 个按键。按回车关闭窗口。\n" << std::flush;
            std::string close; std::getline(std::cin,close);
            return completed==11 ? 0 : 1;
        }
        if (argc == 3 && std::string(argv[1]) == "inspect") { print(lgh::read_snapshot(argv[2])); return 0; }
        if(argc>=8 && argc<=10 && std::string(argv[1])=="acceptance") {
            lgh::require(lgh::live_writes_enabled(),"Acceptance requires the hardware-test build",lgh::Errc::unsupported);
            auto collections=lgh::enumerate_hid(); auto collection=number(argv[2]), index=number(argv[3]);
            lgh::require(collection<collections.size() && (index==255 || (index>=1 && index<=6)),"Invalid collection/device index");
            auto evidence=lgh::read_evidence(argv[4],argv[5],argv[6]);
            const auto first=argc>=9 ? number(argv[8]):1;
            const auto last=argc==10 ? number(argv[9]):0;
            lgh::require(argc!=10 || (last>0 && last>=first),"Invalid acceptance range");
            return lgh::run_acceptance(collections[collection],static_cast<std::uint8_t>(index),evidence,argv[7],first,last);
        }
        if (argc == 4 && std::string(argv[1]) == "compare") {
            auto wired = lgh::read_snapshot(argv[2]), wireless = lgh::read_snapshot(argv[3]);
            lgh::validate_snapshot(wired); lgh::validate_snapshot(wireless);
            std::cout << "Identity: name=" << (wired.identity.name == wireless.identity.name)
                      << " unit=" << (wired.identity.unit_id == wireless.identity.unit_id)
                      << " model=" << (wired.identity.model_id == wireless.identity.model_id)
                      << " raw-firmware=" << (wired.identity.firmware == wireless.identity.firmware)
                      << " device/firmware=" << lgh::same_device(wired.identity,wireless.identity)
                      << "\nCapabilities=" << (wired.caps == wireless.caps) << " sectors=" << (wired.sectors == wireless.sectors) << '\n';
            if (wired.identity.firmware.size() == wireless.identity.firmware.size()) {
                std::cout << "Firmware differing byte offsets:";
                for (std::size_t i=0;i<wired.identity.firmware.size();++i)
                    if(wired.identity.firmware[i]!=wireless.identity.firmware[i]) std::cout << ' ' << i;
                std::cout << '\n';
            }
            for (const auto& [id,bytes] : wired.sectors) {
                auto found=wireless.sectors.find(id);
                if (found == wireless.sectors.end() || bytes != found->second) std::cout << "Storage differs in sector " << id << '\n';
            }
            lgh::require(wired.connection == lgh::Connection::wired && wireless.connection == lgh::Connection::wireless &&
                         lgh::same_storage(wired, wireless), "Wired/wireless identity, capabilities or storage differ");
            std::cout << "Dual-connection identity, firmware, capabilities and storage match (active transport PID may differ). Physical layout acceptance is still required.\n";
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "draft") {
            auto base = lgh::read_snapshot(argv[2]); auto patch = lgh::read_patch(argv[3]);
            auto target = base; target.sectors.at(patch.sector) = lgh::apply_patch(base, patch);
            show_diff(base, target, patch.sector); lgh::write_snapshot(argv[4], target);
            std::cout << "Local draft saved; device not accessed.\n"; return 0;
        }
        if (argc >= 9 && (std::string(argv[1]) == "save" || std::string(argv[1]) == "restore")) {
            const bool restore = std::string(argv[1]) == "restore";
            const int required = restore ? 10 : 9;
            lgh::require(argc >= required && argc <= required + 2, "Invalid save/restore arguments");
            lgh::require(lgh::live_writes_enabled(), "This build disables device writes; finish phase 1 acceptance first", lgh::Errc::unsupported);
            bool onboard = false; std::optional<std::uint8_t> dpi;
            for (int i = required; i < argc; ++i) {
                const std::string flag(argv[i]);
                if (flag == "--use-onboard" && !onboard) onboard = true;
                else if (flag.starts_with("--dpi-slot=") && !dpi && !restore) {
                    auto value = number(flag.c_str()+11); lgh::require(value < 5, "Invalid active DPI slot");
                    dpi = static_cast<std::uint8_t>(value);
                } else throw lgh::Error(lgh::Errc::invalid, "Unknown or duplicate save flag");
            }
            // 所有设备操作留在一个工作线程；未来 Win32 界面可等待完成消息而不阻塞消息循环。
            auto job = std::async(std::launch::async, [&] {
                auto base = lgh::read_snapshot(argv[4]);
                auto evidence = lgh::read_evidence(argv[restore ? 7 : 6], argv[restore ? 8 : 7], argv[restore ? 9 : 8]);
                auto collections = lgh::enumerate_hid(); auto collection = number(argv[2]), index = number(argv[3]);
                lgh::require(collection < collections.size() && (index == 255 || (index >= 1 && index <= 6)), "Invalid collection/device index");
                lgh::HidDevice device(collections[collection], static_cast<std::uint8_t>(index));
                lgh::FileBackups backups(lgh::backup_directory()); lgh::ConfigService service(device,backups);
                if (restore) {
                    auto sector = number(argv[6]);
                    return service.restore(base,lgh::read_snapshot(argv[5]),evidence,static_cast<std::uint16_t>(sector),onboard);
                }
                auto patch = lgh::read_patch(argv[5]); auto target = base;
                target.sectors.at(patch.sector) = lgh::apply_patch(base,patch); show_diff(base,target,patch.sector);
                return service.save(base,patch,evidence,onboard,dpi);
            });
            const auto result = job.get();
            std::cout << result.detail << '\n';
            if (!result.backup.empty()) std::cout << "Backup: " << result.backup << '\n';
            return result.state == lgh::SaveState::success || result.state == lgh::SaveState::unchanged ? 0 : 1;
        }
        std::cout << "LG Hub Lite - phase 1/2 diagnostic CLI\n"
                  << "  enumerate\n  diagnose <collection> <device index: 1..6 receiver, 255 wired> [capture.lghsnap]\n"
                  << "  inspect <capture.lghsnap>\n"
                  << "  button-info <collection> <device index>\n"
                  << "  observe-buttons <collection> <device index> <seconds: 1..60>\n"
                  << "  verify-buttons <collection> <device index> <new-local-log> [earlier-log]\n"
                  << "  compare <wired.lghsnap> <wireless.lghsnap>\n"
                  << "  acceptance <collection> <index> <wired> <wireless> <acceptance> <new-local-log> [first-case] [last-case]\n"
                  << "  draft <base.lghsnap> <patch.txt> <draft.lghsnap>\n"
                  << "  save <collection> <index> <base> <patch> <wired> <wireless> <acceptance> [--use-onboard] [--dpi-slot=0..4]\n"
                  << "  restore <collection> <index> <base> <backup> <sector> <wired> <wireless> <acceptance> [--use-onboard]\n"
                  << "Live writes: " << (lgh::live_writes_enabled() ? "enabled (evidence required)" : "disabled until phase 1 hardware acceptance") << '\n';
        return argc == 1 ? 0 : 2;
    } catch (const std::exception& e) { std::cerr << "Error: " << e.what() << '\n'; return 1; }
}
