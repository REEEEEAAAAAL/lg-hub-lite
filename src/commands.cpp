#include "lgh/core.hpp"
#include <charconv>
#include <fstream>
#include <sstream>
#include <set>

namespace lgh {
namespace {
unsigned number(std::istream& stream, unsigned max) {
    std::string token;
    require(static_cast<bool>(stream >> token), "Missing numeric field");
    unsigned value = 0;
    const auto end = token.data() + token.size();
    const auto [ptr, error] = std::from_chars(token.data(), end, value);
    require(error != std::errc::invalid_argument && ptr == end, "Numbers must be decimal integers");
    require(error == std::errc{} && value <= max, "Numeric field outside range");
    return value;
}
Action action(std::istream& stream) {
    std::string kind; require(static_cast<bool>(stream >> kind), "Missing action kind");
    ActionKind type;
    if (kind == "mouse") type = ActionKind::mouse;
    else if (kind == "key") type = ActionKind::key;
    else if (kind == "media") type = ActionKind::media;
    else if (kind == "special") type = ActionKind::special;
    else if (kind == "disabled") type = ActionKind::disabled;
    else throw Error(Errc::invalid, "Unsupported action kind");
    auto value = static_cast<std::uint16_t>(number(stream, 65535));
    auto modifiers = static_cast<std::uint8_t>(number(stream, 255));
    return {type, value, modifiers};
}
template<class F> void lines(const std::filesystem::path& path, F&& parse) {
    std::ifstream file(path, std::ios::binary);
    require(file.good(), "Cannot open patch/acceptance file");
    std::string line;
    unsigned count = 0;
    while (std::getline(file, line)) {
        require(++count <= 256 && line.size() <= 512, "Patch/acceptance file too large");
        auto comment = line.find('#');
        if (comment != std::string::npos) line.resize(comment);
        std::istringstream stream(line); std::string verb;
        if (!(stream >> verb)) continue;
        parse(verb, stream);
        std::string extra; require(!(stream >> extra), "Unexpected extra field");
    }
    require(file.eof(), "Patch/acceptance read failed");
}
}
Patch read_patch(const std::filesystem::path& path) {
    Patch patch;
    std::set<std::string> fields;
    lines(path, [&](const std::string& verb, std::istream& stream) {
        if (verb != "button") require(fields.insert(verb).second, "Duplicate patch field");
        if (verb == "sector") patch.sector = static_cast<std::uint16_t>(number(stream, 16));
        else if (verb == "rate") patch.rate_hz = number(stream, 1000);
        else if (verb == "dpi") {
            DpiPatch dpi{};
            for (auto& value : dpi.values) value = static_cast<std::uint16_t>(number(stream, 65535));
            dpi.default_index = static_cast<std::uint8_t>(number(stream, 4));
            // 没有 DPI Shift 的设备可能保存 0xff。由 apply_patch 按设备能力核对原字节或有效档位。
            dpi.shift_index = static_cast<std::uint8_t>(number(stream, 255));
            patch.dpi = dpi;
        } else if (verb == "button") {
            auto index = number(stream, 15);
            require(patch.buttons.emplace(index, action(stream)).second, "Duplicate button patch");
        } else throw Error(Errc::invalid, "Unknown patch field: " + verb);
    });
    require(fields.contains("sector") && patch.sector > 0, "Patch requires a target sector");
    return patch;
}
Evidence read_evidence(const std::filesystem::path& wired, const std::filesystem::path& second,
                       const std::filesystem::path& acceptance) {
    Evidence evidence;
    evidence.wired = read_snapshot(wired);
    const auto links = link_support(evidence.wired.identity);
    require(links.has_value(), "Unknown mouse model in validation evidence", Errc::unsupported);
    const auto default_name = *links == LinkSupport::receiver_only ? "wireless-repeat.lghsnap" :
                              *links == LinkSupport::wired_and_receiver ? "wireless.lghsnap" : "wired-repeat.lghsnap";
    const auto second_path = second.empty() ? wired.parent_path() / default_name : second;
    evidence.second = read_snapshot(second_path);
    // 单链路鼠标两次采集的字节可以完全相同，但两条路径不能指向同一份文件。
    require(!std::filesystem::equivalent(wired, second_path), "Two independent capture files are required", Errc::unsupported);
    lines(acceptance, [&](const std::string& verb, std::istream& stream) {
        if (verb == "layout-confirmed") {
            require(!evidence.physical_layout_verified, "Duplicate layout confirmation");
            evidence.physical_layout_verified = true;
        } else if(verb=="native-keyboard-confirmed") {
            require(!evidence.native_keyboard_verified,"Duplicate native keyboard confirmation");
            evidence.native_keyboard_verified=true;
        } else if (verb == "button") evidence.verified_buttons.push_back(number(stream, 15));
        else if (verb == "action") evidence.verified_actions.push_back(action(stream));
        else throw Error(Errc::invalid, "Unknown acceptance field: " + verb);
    });
    evidence.validate_for(evidence.wired);
    return evidence;
}
}
