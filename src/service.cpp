#include "lgh/core.hpp"
#include <algorithm>

namespace lgh {
/** 写入前比较原始板载数据与模式、配置和档位，防止陈旧草稿覆盖外部修改。 */
bool same_save_baseline(const Snapshot& a, const Snapshot& b) {
    return same_storage(a, b) && a.mode == b.mode && a.active_sector == b.active_sector && a.dpi_index == b.dpi_index;
}
SaveResult ConfigService::trial_binding(const Snapshot& base,std::uint16_t sector,unsigned slot,const Action& candidate,const Evidence& evidence) {
    evidence.validate_for(base);
    require(base.mode==1,"Binding acceptance requires existing onboard mode");
    require(slot!=0 && std::find(evidence.verified_buttons.begin(),evidence.verified_buttons.end(),slot)!=evidence.verified_buttons.end(),
            "Trial slot has not been physically verified",Errc::unsupported);
    Patch patch; patch.sector=sector; patch.buttons.emplace(slot,candidate);
    Snapshot target=base; target.sectors.at(sector)=apply_patch(base,patch);
    return transact(base,target,evidence,sector,false,{});
}
SaveResult ConfigService::save(const Snapshot& base, const Patch& patch, const Evidence& evidence,
                               bool allow_mode_switch, std::optional<std::uint8_t> dpi_index) {
    evidence.validate_for(base);
    for (const auto& [slot, action] : patch.buttons) {
        require(std::find(evidence.verified_buttons.begin(), evidence.verified_buttons.end(), slot) != evidence.verified_buttons.end(),
                "Physical button slot has not been verified", Errc::unsupported);
        require(evidence.allows_action(action),
                "Exact native action has not been verified on device", Errc::unsupported);
    }
    Snapshot target = base;
    target.sectors.at(patch.sector) = apply_patch(base, patch);
    if (dpi_index) {
        require(*dpi_index < 5, "Invalid active DPI index");
        auto offset = 3 + 2 * *dpi_index;
        const auto& bytes = target.sectors.at(patch.sector);
        require(bytes[static_cast<std::size_t>(offset)] || bytes[static_cast<std::size_t>(offset + 1)], "Active DPI slot is disabled");
    }
    return transact(base, target, evidence, patch.sector, allow_mode_switch, dpi_index);
}
SaveResult ConfigService::restore(const Snapshot& base, const Snapshot& backup, const Evidence& evidence,
                                  std::uint16_t sector, bool allow_mode_switch) {
    validate_snapshot(backup);
    require(same_device(base.identity, backup.identity) && base.caps == backup.caps, "Backup belongs to another device/format");
    require(sector > 0 && backup.sectors.contains(sector), "Invalid restore sector");
    Snapshot target = base;
    target.sectors.at(sector) = backup.sectors.at(sector);
    // 原始备份也必须保留一个普通左键动作；有效 CRC 并不足以保证配置可用。
    bool left = false;
    const auto& restored = target.sectors.at(sector);
    for (unsigned i = 0; i < layout(target).buttons; ++i) {
        auto p = 32 + 4 * i;
        left |= restored[p] == 0x80 && restored[p+1] == 1 && restored[p+2] == 0 && restored[p+3] == 1;
    }
    require(left, "Backup profile has no normal left button");
    // 原始备份恢复仅恢复选定配置扇区；不写目录、宏存储区，也不解析任何宏指令。
    return transact(base, target, evidence, sector, allow_mode_switch, {}, true);
}
/**
 * base 是编辑前的完整快照，target 是在该快照上应用补丁或替换单个恢复扇区的预期结果。
 * 先持久化并核对原始备份，再比较设备状态，避免备份耗时期间覆盖外部修改。
 * 只写目标扇区，逐字节读回后才激活。设备异常时用新会话核实状态，调用方据此区分
 * 原数据保持、已持久化但激活待核实和写入待核实。完整验证后的快照可作为下一次编辑的基准。
 */
SaveResult ConfigService::transact(const Snapshot& base, const Snapshot& target, const Evidence& evidence,
                                  std::uint16_t sector, bool allow_mode_switch, std::optional<std::uint8_t> dpi_index, bool restoring) {
    evidence.validate_for(base, restoring ? std::optional<std::uint16_t>(sector) : std::nullopt);
    validate_snapshot(target);
    const auto enabled = enabled_profiles(base);
    require(std::find(enabled.begin(), enabled.end(), sector) != enabled.end(), "Target profile is not enabled");
    require(base.mode == 1 || allow_mode_switch, "Saving uses onboard mode; explicit mode-switch confirmation required");
    require(!device_.conflicts_running(), "Close G HUB / Onboard Memory Manager before saving", Errc::conflict);
    auto fresh = device_.read();
    require(same_save_baseline(base, fresh), "Device changed; reload before saving", Errc::conflict);
    const bool changed = base.sectors.at(sector) != target.sectors.at(sector);
    const bool activate = changed || base.active_sector != sector || base.mode != 1 || (dpi_index && *dpi_index != base.dpi_index);
    if (!activate) return {SaveState::unchanged, "No changes; no backup or device write", {}, std::move(fresh)};
    const auto backup = backups_.persist(fresh);
    // 备份可能耗时：在第一条变更命令之前再检查一次外部进程和设备快照。
    require(!device_.conflicts_running(), "Conflicting application started; device not written", Errc::conflict);
    auto before_write = device_.read();
    require(same_save_baseline(fresh, before_write),
            "Device changed during backup; device not written", Errc::conflict);
    auto verify_storage = [&](const Snapshot& readback) { return same_storage(target, readback); };
    if (changed) {
        try {
            device_.write_sector(sector, target.sectors.at(sector));
        } catch (const std::exception& error) {
            // 不重发不确定的写入，也不自动恢复。用新会话确认完整目标/原始状态。
            try {
                device_.reconnect();
                auto actual = device_.read();
                if (verify_storage(actual))
                    return {SaveState::persisted_activation_failed, std::string("Persisted; activation not attempted after I/O error: ") + error.what(), backup};
                if (same_storage(base, actual)) return {SaveState::failed, std::string("Original data verified after write failure: ") + error.what(), backup};
            } catch (const std::exception&) { /* 原始错误与待核实结果一起交给调用方。 */ }
            return {SaveState::uncertain, std::string("Write state requires inspection; do not retry automatically: ") + error.what(), backup};
        }
        try {
            if (!verify_storage(device_.read())) return {SaveState::uncertain, "Readback differs from target; activation skipped", backup};
        } catch (const std::exception& e) {
            try {
                device_.reconnect();
                auto actual = device_.read();
                if (verify_storage(actual)) return {SaveState::persisted_activation_failed,
                    std::string("Persisted after reconnect; activation skipped: ") + e.what(), backup};
                if (same_storage(base, actual)) return {SaveState::failed, "Original storage verified after readback failure", backup};
            } catch (const std::exception&) { /* 无法读取完整状态时保持待核实。 */ }
            return {SaveState::uncertain, std::string("Readback failed; state requires inspection: ") + e.what(), backup};
        }
    }
    try {
        require(!device_.conflicts_running(), "Conflicting application started before activation", Errc::conflict);
        device_.activate(sector, dpi_index);
        auto running = device_.read();
        if (!verify_storage(running)) return {SaveState::uncertain, "Storage changed during activation", backup};
        require(running.mode == 1 && running.active_sector == sector && (!dpi_index || running.dpi_index == *dpi_index),
                "Active profile/DPI verification failed", Errc::protocol);
        auto rate = target.sectors.at(sector)[0];
        if (base.caps.rate_mask) require(running.rate_ms == rate, "Runtime report rate verification failed", Errc::protocol);
        if (!base.caps.dpi_values.empty()) {
            require(running.dpi_index < 5, "Runtime DPI slot is invalid", Errc::protocol);
            auto offset = static_cast<std::size_t>(3 + 2 * running.dpi_index);
            const auto& data = target.sectors.at(sector);
            auto expected = static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
            require(expected && running.current_dpi == expected, "Runtime DPI verification failed", Errc::protocol);
        }
        return {SaveState::success, "Persisted, byte-for-byte readback and runtime state verified", backup, std::move(running)};
    } catch (const std::exception& e) {
        // 激活命令同样不能自动重发；重新读取后分别报告持久化与运行状态。
        try {
            device_.reconnect();
            if (verify_storage(device_.read())) return {SaveState::persisted_activation_failed,
                std::string("Storage verified; activation requires verification: ") + e.what(), backup};
        } catch (const std::exception&) { /* 保存结果必须保留不确定性。 */ }
        return {SaveState::uncertain, std::string("Activation/storage requires verification: ") + e.what(), backup};
    }
}
}
