#include "lgh/windows.hpp"
#include <algorithm>
#include <iostream>
#include <iomanip>

namespace {
void print(const lgh::Snapshot& s) {
    std::cout << "Device: " << s.identity.name << "\nConnection: "
              << (s.connection == lgh::Connection::wired ? "USB wired" : "LIGHTSPEED receiver")
              << "\nProtocol: " << unsigned(s.protocol_version[0]) << '.' << unsigned(s.protocol_version[1]) << '\n';
    for (auto [feature, index] : s.feature_indices)
        std::cout << "Feature 0x" << std::hex << feature << " -> 0x" << unsigned(index) << std::dec << (index ? "\n" : " (unsupported)\n");
    std::cout << "Firmware layers: " << s.identity.firmware.size() / 16 << "\nMemory descriptor:";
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
    auto result = std::stoul(value, &end, 10);
    lgh::require(end == value.size() && result <= 65535, "Invalid numeric argument");
    return static_cast<unsigned>(result);
}
}
int main(int argc, char** argv) {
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
        if (argc == 3 && std::string(argv[1]) == "inspect") { print(lgh::read_snapshot(argv[2])); return 0; }
        std::cout << "LG Hub Lite - phase 1/2 diagnostic CLI\n"
                  << "  enumerate\n  diagnose <collection> <device index: 1..6 receiver, 255 wired> [capture.lghsnap]\n"
                  << "  inspect <capture.lghsnap>\n"
                  << "Live writes are disabled until phase 1 hardware acceptance.\n";
        return argc == 1 ? 0 : 2;
    } catch (const std::exception& e) { std::cerr << "Error: " << e.what() << '\n'; return 1; }
}
