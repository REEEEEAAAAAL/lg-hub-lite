#include "guide_window.hpp"
#include "guide_strings.hpp"
#include "language_preference.hpp"

#include <algorithm>
#include <iostream>
#include <iomanip>
#include <future>
#include <fstream>
#include <set>
#include <regex>
#include <sstream>
#include <windows.h>

namespace guide = lgh::guide;
namespace {
std::atomic_bool console_cancelled{false};
BOOL WINAPI cancel_button_wait(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    console_cancelled = true;
    return TRUE;
}
/** 仅在接收按键期间接管 Ctrl+C，让 HID 会话先关闭临时报告，再退出本轮。 */
struct ConsoleButtonWait {
    ConsoleButtonWait() {
        console_cancelled = false;
        lgh::require(SetConsoleCtrlHandler(cancel_button_wait, TRUE), "Cannot handle console cancellation");
    }
    ~ConsoleButtonWait() { SetConsoleCtrlHandler(cancel_button_wait, FALSE); }
};
const char* link_support_text(lgh::LinkSupport links) {
    return links == lgh::LinkSupport::receiver_only ? "receiver-only" :
           links == lgh::LinkSupport::wired_and_receiver ? "wired-and-receiver" : "wired-only";
}

void print(const lgh::Snapshot& s, std::ostream& out = std::cout) {
    out << "Device: " << s.identity.name << "\nConnection: "
        << (s.connection == lgh::Connection::wired ? "USB wired" : "LIGHTSPEED receiver")
        << "\nKnown model: " << (lgh::mouse_model(s.identity) ? lgh::mouse_model(s.identity)->name : "Unlisted")
        << "\nProtocol: " << unsigned(s.protocol_version[0]) << '.' << unsigned(s.protocol_version[1]) << '\n';
    // 向导依据通过 HID++ 识别的鼠标选择快照组合，共享接收器的 USB PID 无法区分配对型号。
    if (const auto links = lgh::link_support(s.identity))
        out << "Capture links: " << link_support_text(*links) << '\n';
    for (auto [feature, index] : s.feature_indices)
        out << "Feature 0x" << std::hex << feature << " -> 0x" << unsigned(index) << std::dec << (index ? "\n" : " (unsupported)\n");
    out << "Firmware layers: " << s.identity.firmware.size() / 16 << '\n';
    for (std::size_t offset=0; offset+15<s.identity.firmware.size(); offset+=16) {
        const auto& f=s.identity.firmware;
        out << "  layer " << offset/16 << " type=" << unsigned(f[offset]&15) << " version="
            << std::hex << unsigned(f[offset+4]) << '.' << unsigned(f[offset+5])
            << " build=" << lgh::be16(f,offset+6) << std::dec << '\n';
    }
    out << "Memory descriptor:";
    for (auto b : s.caps.descriptor) out << ' ' << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
    out << std::dec << "\nDPI capabilities:";
    for (auto v : s.caps.dpi_values) out << ' ' << v;
    out << " step=" << s.caps.dpi_step << " current=" << s.current_dpi << "\nSupported report rates (Hz):";
    for (unsigned i = 1; i <= 8; ++i) if (s.caps.rate_mask & (1u << (i - 1))) out << ' ' << 1000.0 / i;
    out << "\nMode=" << unsigned(s.mode) << " active sector=" << unsigned(s.active_sector)
        << " DPI slot=" << unsigned(s.dpi_index) << " current rate(ms)=" << unsigned(s.rate_ms) << '\n';
    for (const auto& [sector, bytes] : s.sectors)
        out << "Sector " << sector << ": " << bytes.size() << " bytes CRC=" << (lgh::valid_crc(bytes) ? "valid" : "INVALID") << '\n';
    try {
        lgh::validate_snapshot(s);
        const auto layout = lgh::layout(s);
        for (auto sector : lgh::enabled_profiles(s)) {
            const auto& bytes = s.sectors.at(sector);
            out << "Profile sector " << sector << " DPI:";
            for (unsigned i = 0; i < 5; ++i) out << ' ' << (bytes[3 + 2 * i] | (bytes[4 + 2 * i] << 8));
            out << " default=" << unsigned(bytes[1]) << " shift=" << unsigned(bytes[2]) << '\n';
            for (unsigned i = 0; i < layout.buttons; ++i)
                out << "  Protocol button slot " << i << ": " << lgh::describe_binding(std::span(bytes).subspan(32 + 4 * i, 4)) << '\n';
        }
        out << "Known format. Hardware writes require matching captures and physical-layout validation.\n";
    } catch (const lgh::Error& e) { out << "Read-only format: " << e.what() << '\n'; }
}

/** 名称和可选的手工观测日志也可能含设备编号，统一处理连续和分隔书写的十六进制字节。 */
std::string redact_unit_id(std::string text, const lgh::Bytes& unit) {
    if (unit.size() != 4) return text;
    std::ostringstream pattern;
    for (std::size_t i = 0; i < unit.size(); ++i) {
        if (i) pattern << "[ :.-]*";
        pattern << std::hex << std::setw(2) << std::setfill('0') << unsigned(unit[i]);
    }
    return std::regex_replace(text, std::regex(pattern.str(), std::regex::icase), "[redacted]");
}
/** 导出已剥离 unit_id 序列号的 Markdown 设备适配报告，可直接用于提报新鼠标。 */
void write_contribution_report(const lgh::Snapshot& s, const std::optional<std::filesystem::path>& buttons_log, std::ostream& out) {
    const lgh::UiLocale tr{lgh::preferred_language()};
    out << tr(guide::reportTitle)
        << "- Device: `" << s.identity.name << "`\n"
        << "- Model ID slots (0x0003):";
    if (s.identity.model_id.size() == 6) {
        for (std::size_t i = 0; i < 6; i += 2) {
            const auto pid = lgh::be16(s.identity.model_id, i);
            out << (i ? ", " : " ") << "`0x" << std::hex << std::setw(4) << std::setfill('0') << pid << std::dec << "`";
        }
    } else {
        out << " unavailable";
    }
    out << '\n';
    if (const auto links = lgh::link_support(s.identity))
        out << "- Inferred link support: `" << link_support_text(*links) << "`\n";
    out << tr(guide::reportSummary);
    print(s, out);
    out << "```\n";
    if (buttons_log) {
        std::ifstream file(*buttons_log);
        lgh::require(file.good(), "Cannot read button observation log");
        out << tr(guide::reportSignals);
        std::string line;
        unsigned count = 0;
        while (std::getline(file, line)) {
            lgh::require(++count <= 128 && line.size() <= 512, "Observation log too large");
            out << line << '\n';
        }
        out << "```\n";
    }
}
/** CLI 的宽字符参数和观测日志的 ASCII 数字共用同一十进制范围检查。 */
template<class Char>
unsigned number(const Char* text) {
    lgh::require(*text, "Invalid numeric argument");
    unsigned value = 0;
    for (; *text; ++text) {
        lgh::require(*text >= '0' && *text <= '9', "Invalid numeric argument");
        value = value * 10 + static_cast<unsigned>(*text - '0');
        lgh::require(value <= 65535, "Invalid numeric argument");
    }
    return value;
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
// 保留 Windows 传入的 UTF-16 路径，避免用户名和验证文件夹名经过系统 ANSI 代码页。
int wmain(int argc, wchar_t** argv) {
    const std::wstring_view command = argc > 1 ? argv[1] : L"";
    // 引导文案使用 UTF-8；独立控制台不继承 Codex 终端的代码页。
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    try {
        if (argc == 2 && command == L"enumerate") {
            const auto collections = lgh::enumerate_hid();
            for (std::size_t i = 0; i < collections.size(); ++i) {
                const auto& c = collections[i];
                std::cout << i << ": VID=0x" << std::hex << c.vid << " PID=0x" << c.pid
                          << " usage=0x" << c.usage_page << ':' << c.usage << std::dec
                          << " input=" << c.input_size << " output=" << c.output_size << '\n';
            }
            return 0;
        }
        if (argc >= 4 && argc <= 5 && command == L"diagnose") {
            auto collections = lgh::enumerate_hid();
            auto collection = number(argv[2]), index = number(argv[3]);
            lgh::require(collection < collections.size() && (index == 255 || (index >= 1 && index <= 6)), "Invalid collection/device index");
            lgh::HidDevice device(collections[collection], static_cast<std::uint8_t>(index));
            auto first = device.read_diagnostic();
            print(first);
            auto second = device.read_diagnostic();
            lgh::require(lgh::same_storage(first, second), "Repeated reads differ; no stable capture saved", lgh::Errc::conflict);
            if (argc == 5) { lgh::write_snapshot(argv[4], second); std::cout << "Stable capture saved (contains private device identity).\n"; }
            std::cout << "Read-only diagnosis complete; no settings changed.\n";
            return 0;
        }
        if ((argc==4 && command == L"button-info") || (argc==5 && command == L"observe-buttons")) {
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
        if((argc==5 || argc==6) && (command == L"verify-buttons" || command == L"verify-buttons-gui")) {
            const lgh::UiLocale tr{lgh::preferred_language()};
            SetConsoleTitleW(tr(guide::consoleTitle));
            const std::filesystem::path log_path(argv[4]);
            lgh::require(!std::filesystem::exists(log_path),"Observation log already exists");
            auto collections=lgh::enumerate_hid(); auto collection=number(argv[2]), index=number(argv[3]);
            lgh::require(collection<collections.size() && (index==255 || (index>=1 && index<=6)),"Invalid collection/device index");
            lgh::HidDevice device(collections[collection],static_cast<std::uint8_t>(index));
            const auto info=device.button_info();
            const auto* model = device.button_model();
            const auto labels = lgh::button_guide_labels(model, info.count, tr);
            const auto total = std::to_string(labels.size());
            if (lgh::live_writes_enabled())
                lgh::require(!device.conflicts_running(), tr(guide::closeTools), lgh::Errc::conflict);
            std::set<unsigned> observed;
            std::map<std::string,unsigned> previous;
            if(argc==6) {
                std::ifstream old(std::filesystem::path{argv[5]}); lgh::require(old.good(),"Cannot read earlier observation log");
                std::string line; unsigned lines=0;
                const std::string prefix="OBSERVED spy-bit=";
                while(std::getline(old,line)) {
                    lgh::require(++lines<=128 && line.size()<=512,"Earlier observation log too large");
                    if(!line.starts_with(prefix)) continue;
                    auto marker=line.find(" physical=",prefix.size());
                    lgh::require(marker!=std::string::npos,"Malformed earlier observation");
                    const auto bit_text=line.substr(prefix.size(),marker-prefix.size());
                    auto bit=number(bit_text.c_str()); auto label=line.substr(marker+10);
                    // 旧版给所有鼠标使用 G502 的中部侧键标签。G304 的同一提示对应前侧键。
                    if (model && model->wireless_pid == 0x4074 && label == "Thumb FORWARD (middle)")
                        label = "Thumb FORWARD (front)";
                    lgh::require(bit<info.count && std::any_of(labels.begin(),labels.end(),[&](const auto& entry){ return label==entry.id; }) &&
                        observed.insert(bit).second && previous.emplace(label,bit).second,"Ambiguous earlier observation");
                }
                lgh::require(old.eof(),"Cannot finish reading earlier observations");
            }
            std::ofstream log(log_path);
            lgh::require(log.good(),"Cannot create observation log");
            log << "Physical-button observations; spy bits are not automatically onboard slots.\n";
            for(const auto& [label,bit]:previous) log << "OBSERVED spy-bit=" << bit << " physical=" << label << '\n';
            log << std::flush;
            std::unique_ptr<lgh::ButtonGuideWindow> window;
            if (command == L"verify-buttons-gui") window = std::make_unique<lgh::ButtonGuideWindow>(tr);
            const std::string mode = lgh::live_writes_enabled() ? tr(guide::signalsOnly) :
                tr(guide::passiveOnly);
            std::string status = previous.empty() ? mode : mode + tr(guide::retained) + std::to_string(previous.size()) + tr(guide::entries);
            const std::string model_name = model ? std::string(model->name) : tr(guide::mouse);
            auto completed = previous.size();
            bool finish = false;
            for (std::size_t step = 0; !finish && step < labels.size(); ++step) {
                const auto& label = labels[step];
                if (previous.contains(label.id)) continue;
                const auto title = model_name + tr(guide::step) + std::to_string(step+1) + "/" + total + tr(guide::stepLabel) + label.caption;
                for (;;) {
                    std::string answer;
                    if (window) answer = window->choose(title, status);
                    else {
                        std::cout << status << "\n\n" << title << tr(guide::ready) << std::flush;
                        if (!std::getline(std::cin, answer)) answer = "2";
                    }
                    if (answer == "2") { finish = true; break; }
                    if (answer == "1") { log << "UNOBSERVED " << label.id << '\n' << std::flush; status = tr(guide::skipped); break; }
                    if (!answer.empty()) continue;
                    try {
                        std::optional<unsigned> bit;
                        if (window) bit = window->observe(device, info);
                        else {
                            ConsoleButtonWait wait;
                            bit = device.observe_button(info, 30, [&] {
                                std::cout << tr(guide::press) << label.caption << '\n' << std::flush;
                            }, console_cancelled);
                        }
                        if (!bit) {
                            status = tr(guide::noSignal);
                            if (!lgh::live_writes_enabled()) status += mode;
                            continue;
                        }
                        if (!observed.insert(*bit).second) { status = tr(guide::duplicate); continue; }
                        log << "OBSERVED spy-bit=" << *bit << " physical=" << label.id << '\n' << std::flush;
                        lgh::require(log.good(), "Cannot persist observation log");
                        status = tr(guide::recorded) + label.caption + tr(guide::bit) + std::to_string(*bit) + tr(guide::period);
                        ++completed;
                        break;
                    } catch (const lgh::Error& e) {
                        if (e.code == lgh::Errc::cancelled) {
                            if (!window) { finish = true; break; }
                            status = tr(guide::cancelled);
                        } else if (e.code == lgh::Errc::conflict)
                            status = tr(guide::multiple);
                        else throw;
                    }
                }
            }
            log << "END observed=" << completed << "/" << total << "; onboard-slot acceptance remains separate.\n" << std::flush;
            lgh::require(log.good(), "Cannot finalize observation log");
            const auto summary = tr(guide::total) + std::to_string(completed) + "/" + total + tr(guide::buttons);
            if (window) window->finish(status + "\r\n\r\n" + summary);
            else {
                std::cout << status << "\n" << summary << tr(guide::pressToClose) << std::flush;
                std::string close; if (!finish) std::getline(std::cin, close);
            }
            return completed == labels.size() ? 0 : 1;
        }
        if (argc == 3 && command == L"inspect") { print(lgh::read_snapshot(argv[2])); return 0; }
        if ((argc == 3 || argc == 4 || argc == 5) && command == L"report") {
            const auto snapshot = lgh::read_snapshot(argv[2]);
            std::optional<std::filesystem::path> buttons_log;
            if (argc == 5) buttons_log = std::filesystem::path(argv[4]);
            std::ostringstream report;
            write_contribution_report(snapshot, buttons_log, report);
            const auto redacted = redact_unit_id(report.str(), snapshot.identity.unit_id);
            if (argc >= 4 && std::wstring_view(argv[3]) != L"-") {
                const std::filesystem::path dst(argv[3]);
                if (std::filesystem::exists(dst))
                    lgh::require(!std::filesystem::equivalent(dst, argv[2]) &&
                                 (!buttons_log || !std::filesystem::equivalent(dst, *buttons_log)),
                                 "Report output would overwrite an input file");
                std::ofstream out(dst, std::ios::binary | std::ios::trunc);
                lgh::require(out.good(), "Cannot create contribution report");
                out << redacted;
                out.close();
                lgh::require(out.good(), "Cannot write contribution report");
            } else std::cout << redacted;
            return 0;
        }
        if(argc>=8 && argc<=10 && command == L"acceptance") {
            lgh::require(lgh::live_writes_enabled(),"Acceptance requires the hardware-test build",lgh::Errc::unsupported);
            auto collections=lgh::enumerate_hid(); auto collection=number(argv[2]), index=number(argv[3]);
            lgh::require(collection<collections.size() && (index==255 || (index>=1 && index<=6)),"Invalid collection/device index");
            auto evidence=lgh::read_evidence(argv[4],argv[5],argv[6]);
            const auto first=argc>=9 ? number(argv[8]):1;
            const auto last=argc==10 ? number(argv[9]):0;
            lgh::require(argc!=10 || (last>0 && last>=first),"Invalid acceptance range");
            return lgh::run_acceptance(collections[collection],static_cast<std::uint8_t>(index),evidence,argv[7],first,last);
        }
        if (argc == 4 && command == L"compare") {
            auto wired = lgh::read_snapshot(argv[2]), second = lgh::read_snapshot(argv[3]);
            std::cout << "Identity: name=" << (wired.identity.name == second.identity.name)
                      << " unit=" << (wired.identity.unit_id == second.identity.unit_id)
                      << " model=" << (wired.identity.model_id == second.identity.model_id)
                      << " raw-firmware=" << (wired.identity.firmware == second.identity.firmware)
                      << " device/firmware=" << lgh::same_device(wired.identity,second.identity)
                      << "\nCapabilities=" << (wired.caps == second.caps) << " sectors=" << (wired.sectors == second.sectors) << '\n';
            if (wired.identity.firmware.size() == second.identity.firmware.size()) {
                std::cout << "Firmware differing byte offsets:";
                for (std::size_t i=0;i<wired.identity.firmware.size();++i)
                    if(wired.identity.firmware[i]!=second.identity.firmware[i]) std::cout << ' ' << i;
                std::cout << '\n';
            }
            for (const auto& [id,bytes] : wired.sectors) {
                auto found=second.sectors.find(id);
                if (found == second.sectors.end() || bytes != found->second) std::cout << "Storage differs in sector " << id << '\n';
            }
            lgh::validate_captures(wired, second);
            std::cout << "Device identity, firmware, capabilities and storage match. Physical layout acceptance is still required.\n";
            return 0;
        }
        if (argc == 5 && command == L"draft") {
            auto base = lgh::read_snapshot(argv[2]); auto patch = lgh::read_patch(argv[3]);
            auto target = base; target.sectors.at(patch.sector) = lgh::apply_patch(base, patch);
            show_diff(base, target, patch.sector); lgh::write_snapshot(argv[4], target);
            std::cout << "Local draft saved; device not accessed.\n"; return 0;
        }
        if (argc >= 9 && (command == L"save" || command == L"restore")) {
            const bool restore = command == L"restore";
            const int required = restore ? 10 : 9;
            lgh::require(argc >= required && argc <= required + 2, "Invalid save/restore arguments");
            lgh::require(lgh::live_writes_enabled(), "This build disables device writes; finish phase 1 acceptance first", lgh::Errc::unsupported);
            bool onboard = false; std::optional<std::uint8_t> dpi;
            for (int i = required; i < argc; ++i) {
                const std::wstring_view flag(argv[i]);
                if (flag == L"--use-onboard" && !onboard) onboard = true;
                else if (flag.starts_with(L"--dpi-slot=") && !dpi && !restore) {
                    auto value = number(flag.data()+11); lgh::require(value < 5, "Invalid active DPI slot");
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
            if (!result.backup.empty()) {
                const auto path = result.backup.u8string();
                std::cout << "Backup: " << std::quoted(std::string(path.begin(), path.end())) << '\n';
            }
            return result.state == lgh::SaveState::success || result.state == lgh::SaveState::unchanged ? 0 : 1;
        }
        std::cout << "LG Hub Lite - phase 1/2 diagnostic CLI\n"
                  << "  enumerate\n  diagnose <collection> <device index: 1..6 receiver, 255 wired> [capture.lghsnap]\n"
                  << "  inspect <capture.lghsnap>\n"
                  << "  report <capture.lghsnap> [output.md|-] [buttons-log.txt]\n"
                  << "  button-info <collection> <device index>\n"
                  << "  observe-buttons <collection> <device index> <seconds: 1..60>\n"
                  << "  verify-buttons <collection> <device index> <new-local-log> [earlier-log]\n"
                  << "  verify-buttons-gui <collection> <device index> <new-local-log> [earlier-log]\n"
                  << "  compare <first.lghsnap> <second.lghsnap>\n"
                  << "  acceptance <collection> <index> <wired> <wireless> <validation> <new-local-log> [first-case] [last-case] (G502 X LIGHTSPEED)\n"
                  << "  draft <base.lghsnap> <patch.txt> <draft.lghsnap>\n"
                  << "  save <collection> <index> <base> <patch> <first-capture> <second-capture> <validation> [--use-onboard] [--dpi-slot=0..4]\n"
                  << "  restore <collection> <index> <base> <backup> <sector> <first-capture> <second-capture> <validation> [--use-onboard]\n"
                  << "Live writes: " << (lgh::live_writes_enabled() ? "enabled (evidence required)" : "disabled in this build") << '\n';
        return argc == 1 ? 0 : 2;
    } catch (const std::exception& e) { std::cerr << "Error: " << e.what() << '\n'; return 1; }
}
