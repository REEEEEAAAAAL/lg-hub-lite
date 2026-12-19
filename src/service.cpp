#include "lgh/core.hpp"
#include <algorithm>

namespace lgh {
namespace {
bool same_selection(const Snapshot& a, const Snapshot& b) {
    return a.mode == b.mode && a.active_sector == b.active_sector && a.dpi_index == b.dpi_index;
}

/**
 * 恢复、切换和删除后的备用配置都可能直接来自原始页。CRC 正确只说明字节完整。
 * 用现有编码器检查 DPI 引用、步长和普通左键，原始页本身不重新编码，保留未知字段。
 */
ProfileSettings checked_profile(const Snapshot& snapshot, std::uint16_t sector) {
    auto settings = profile_settings(snapshot, sector);
    Patch check;
    check.sector = sector;
    check.dpi = settings.dpi;
    (void)apply_patch(snapshot, check);
    if (snapshot.caps.rate_mask) {
        const auto ms = snapshot.sectors.at(sector)[0];
        require(ms >= 1 && ms <= 8 && (snapshot.caps.rate_mask & (1u << (ms - 1))),
                "Profile report rate unsupported by device");
    }
    return settings;
}

/** 核对板载激活后的档位、传感器和回报率。未指定档位时读取设备实际选中的档位。 */
void verify_runtime(const Snapshot& running, std::uint16_t sector, std::optional<std::uint8_t> slot) {
    require(running.mode == 1 && running.active_sector == sector && (!slot || running.dpi_index == *slot),
            "Active profile/DPI verification failed", Errc::protocol);
    const auto& data = running.sectors.at(sector);
    if (running.caps.rate_mask) require(running.rate_ms == data[0], "Runtime report rate verification failed", Errc::protocol);
    if (!running.caps.dpi_values.empty()) {
        require(running.dpi_index < 5, "Runtime DPI slot is invalid", Errc::protocol);
        const auto offset = static_cast<std::size_t>(3 + 2 * running.dpi_index);
        const auto expected = static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
        require(expected && runtime_dpi_matches(running, expected, running.current_dpi),
                "Runtime DPI verification failed", Errc::protocol);
    }
}

/** 先持久化可读回的完整备份，再检查备份期间设备或冲突工具是否发生变化。 */
std::filesystem::path backup_for_write(Device& device, BackupStore& backups, const Snapshot& fresh) {
    auto backup = backups.persist(fresh);
    require(!device.conflicts_running(), "Conflicting application started; device not written", Errc::conflict);
    require(same_save_baseline(fresh, device.read()), "Device changed during backup; device not written", Errc::conflict);
    // 完整读回跨越数十次 HID 请求，期间其他配置工具可能已启动。
    require(!device.conflicts_running(), "Conflicting application started during readback; device not written", Errc::conflict);
    return backup;
}
}

void validate_active_profile(const Snapshot& snapshot) {
    require(snapshot.mode == 1 && snapshot.active_sector, "Select an onboard profile before testing");
    (void)checked_profile(snapshot, snapshot.active_sector);
    verify_runtime(snapshot, snapshot.active_sector, snapshot.dpi_index);
}

Snapshot switch_onboard_runtime(Device& device, const Snapshot& base, const Evidence& evidence,
                                std::uint16_t sector, std::optional<std::uint8_t> slot, bool allow_mode_switch) {
    require(!device.conflicts_running(), "Close G HUB / Onboard Memory Manager before switching", Errc::conflict);
    const auto fresh = device.read();
    require(same_storage(base, fresh) && fresh.mode == base.mode && (!slot || fresh.active_sector == sector),
            "Device changed; reload before switching", Errc::conflict);
    require(fresh.mode == 1 || (allow_mode_switch && !slot), "Switching to onboard mode requires confirmation");
    evidence.validate_for(fresh);
    const auto settings = checked_profile(fresh, sector);
    // 显式选择配置时回到该配置的默认档位，选择 DPI 时继续使用同一板载配置。
    const auto index = slot.value_or(settings.dpi.default_index);
    require(index < settings.dpi.values.size() && settings.dpi.values[index], "Active DPI slot is disabled");
    require(!device.conflicts_running(), "Conflicting application started before switching", Errc::conflict);
    if (fresh.mode == 1 && fresh.active_sector == sector && fresh.dpi_index == index &&
        runtime_dpi_matches(fresh, settings.dpi.values[index], fresh.current_dpi)) {
        verify_runtime(fresh, sector, index);
        return fresh;
    }
    device.activate(sector, index);
    auto running = device.read();
    require(same_storage(fresh, running), "Device changed during activation", Errc::conflict);
    verify_runtime(running, sector, index);
    return running;
}

SaveResult ConfigService::change_profile(const Snapshot& base, const Evidence& evidence, std::uint16_t sector,
                                         std::optional<std::uint16_t> source) {
    evidence.validate_for(base);
    require(sector > 0 && sector <= layout(base).profiles, "Invalid profile sector");
    const auto enabled = enabled_profiles(base);
    const bool already_enabled = std::find(enabled.begin(), enabled.end(), sector) != enabled.end();
    require(source ? !already_enabled : already_enabled && enabled.size() > 1,
            "Cannot replace an enabled profile or disable the last profile");

    Snapshot prepared = base;
    if (source) {
        (void)checked_profile(base, *source);
        prepared.sectors.at(sector) = base.sectors.at(*source);
    }
    Snapshot target = prepared;
    set_profile_enabled(target, sector, source.has_value());
    const auto& directory = target.sectors.at(0);
    validate_snapshot(target);

    std::uint16_t fallback = 0;
    std::optional<std::uint8_t> fallback_slot;
    if (!source && base.mode == 1 && base.active_sector == sector) {
        fallback = enabled.front() == sector ? enabled.at(1) : enabled.front();
        fallback_slot = checked_profile(base, fallback).dpi.default_index;
    }
    require(!device_.conflicts_running(), "Close G HUB / Onboard Memory Manager before saving", Errc::conflict);
    const auto fresh = device_.read();
    require(same_save_baseline(base, fresh), "Device changed; reload before saving", Errc::conflict);
    const auto backup = backup_for_write(device_, backups_, fresh);
    auto expected = fresh;
    if (fallback_slot) {
        expected.active_sector = static_cast<std::uint8_t>(fallback);
        expected.dpi_index = *fallback_slot;
    }
    auto verify_target = [&](const Snapshot& actual) {
        require(same_storage(target, actual) && same_selection(expected, actual),
                "Profile directory or runtime selection differs from target", Errc::protocol);
        if (fallback_slot) verify_runtime(actual, fallback, fallback_slot);
    };
    bool directory_submitted = false;
    try {
        if (source && !same_storage(base, prepared)) {
            device_.write_sector(sector, prepared.sectors.at(sector));
            require(same_save_baseline(prepared, device_.read()), "New profile sector readback failed", Errc::protocol);
        }
        if (fallback_slot) {
            device_.activate(fallback, fallback_slot);
            const auto running = device_.read();
            require(same_save_baseline(expected, running), "Device changed during profile activation", Errc::conflict);
            verify_runtime(running, fallback, fallback_slot);
        }
        require(!device_.conflicts_running(), "Conflicting application started before directory write", Errc::conflict);
        directory_submitted = true;
        device_.write_profile_directory(directory);
        auto actual = device_.read();
        verify_target(actual);
        return {SaveState::success, "Profile directory verified", backup, std::move(actual)};
    } catch (const std::exception& e) {
        // 新槽位未验证时不更新目录。连接中断后只读回核实，不重复提交目录。
        try {
            device_.reconnect();
            auto actual = device_.read();
            if (same_storage(base, actual))
                return {SaveState::failed, std::string("Profile directory unchanged: ") + e.what(), backup};
            if (same_storage(prepared, actual))
                return {SaveState::failed, std::string("Disabled profile copied, directory unchanged: ") + e.what(),
                        backup, {}, true};
            // 复制或切换失败时尚未提交目录。外部写入即使碰巧符合目标，也不能当成本次成功。
            if (!directory_submitted) return {SaveState::uncertain, e.what(), backup};
            verify_target(actual);
            return {SaveState::success, "Profile directory verified after reconnect", backup, std::move(actual)};
        } catch (const std::exception&) { /* 目标状态无法验证，保留原始错误和备份。 */ }
        return {SaveState::uncertain, e.what(), backup};
    }
}

/** 写入前比较原始板载数据与模式、配置和档位，防止陈旧草稿覆盖外部修改。 */
bool same_save_baseline(const Snapshot& a, const Snapshot& b) {
    return same_storage(a, b) && same_selection(a, b);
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
    } else if (patch.dpi && base.mode == 1 && base.active_sector == patch.sector &&
               base.dpi_index < patch.dpi->values.size() && !patch.dpi->values[base.dpi_index]) {
        // CLI 也必须明确选择替代档，不能等固件应用一个已停用的运行档位后才发现错误。
        require(!profile_settings(base, patch.sector).dpi.values[base.dpi_index],
                "Select another active DPI slot before disabling the current one");
    }
    return transact(base, target, evidence, patch.sector, allow_mode_switch, dpi_index);
}
SaveResult ConfigService::restore(const Snapshot& base, const Snapshot& backup, const Evidence& evidence,
                                  std::uint16_t sector, bool allow_mode_switch) {
    validate_snapshot(backup);
    require(same_device(base.identity, backup.identity) && base.caps == backup.caps, "Backup belongs to another device/format");
    require(sector > 0 && base.sectors.contains(sector) && backup.sectors.contains(sector), "Invalid restore sector");
    Snapshot target = base;
    target.sectors.at(sector) = backup.sectors.at(sector);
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
    (void)checked_profile(target, sector);
    require(base.mode == 1 || allow_mode_switch, "Saving uses onboard mode; explicit mode-switch confirmation required");
    require(!device_.conflicts_running(), "Close G HUB / Onboard Memory Manager before saving", Errc::conflict);
    auto fresh = device_.read();
    require(same_save_baseline(base, fresh), "Device changed; reload before saving", Errc::conflict);
    const bool changed = base.sectors.at(sector) != target.sectors.at(sector);
    const bool activate = changed || base.active_sector != sector || base.mode != 1 || (dpi_index && *dpi_index != base.dpi_index);
    if (!activate) {
        // 即使没有要写的字节，运行 DPI 仍可能被临时预览或其他程序改过。
        verify_runtime(fresh, sector, dpi_index);
        return {SaveState::unchanged, "No changes; no backup or device write", {}, std::move(fresh)};
    }
    const auto backup = backup_for_write(device_, backups_, fresh);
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
            const auto actual = device_.read();
            if (!verify_storage(actual)) return {SaveState::uncertain, "Readback differs from target; activation skipped", backup};
            // 扇区已落盘也不能覆盖写入期间的新选择，尤其不能把刚切回主机模式的鼠标强制切到板载。
            if (!same_selection(target, actual))
                return {SaveState::persisted_activation_failed, "Runtime selection changed during write; activation skipped", backup};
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
        verify_runtime(running, sector, dpi_index);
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
