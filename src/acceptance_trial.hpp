#pragma once
#include "lgh/core.hpp"

namespace lgh {
/** 多步试验只沿用事务核实过的读回，避免把两步之间的外部修改当成自己的改动。 */
inline Snapshot verified_trial_result(SaveResult result) {
    require((result.state == SaveState::success || result.state == SaveState::unchanged) &&
            result.verified_snapshot.has_value(), result.detail, Errc::protocol);
    return std::move(*result.verified_snapshot);
}

/**
 * 每项验收只会修改一个配置。允许该页仍是上次确认的试验结果，或已经恢复为原始字节。
 * 按键测试本身会改变生效配置和档位，所以先比较完整存储，再单独恢复并核对运行选择。
 */
inline Snapshot restore_acceptance_trial(Device& device, BackupStore& backups, const Evidence& evidence,
                                         const Snapshot& baseline, const Snapshot& trial, std::uint16_t sector) {
    evidence.validate_for(baseline);
    validate_active_profile(baseline);
    require(sector > 0 && baseline.sectors.contains(sector), "Invalid trial sector");
    ConfigService service(device, backups);
    auto fresh = device.read();
    if (!same_storage(baseline, fresh)) {
        auto expected = baseline;
        expected.sectors.at(sector) = trial.sectors.at(sector);
        require(same_storage(expected, trial) && same_storage(expected, fresh),
                "Unverified device changes. Reload and inspect the backup before restoring.", Errc::conflict);
        fresh = verified_trial_result(service.restore(fresh, baseline, evidence, sector, true));
    }
    Patch patch;
    patch.sector = baseline.active_sector;
    auto final = verified_trial_result(service.save(fresh, patch, evidence, true, baseline.dpi_index));
    require(same_save_baseline(baseline, final), "Acceptance baseline was not restored", Errc::protocol);
    return final;
}
}
