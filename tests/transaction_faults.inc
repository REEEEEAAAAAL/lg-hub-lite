/** 同一笔操作分别在提交、读回和激活附近中断，再改变重连结果，验证状态分类和实际副作用。 */
void check_interrupted_transactions() {
    enum Stage { before_commit, after_commit, readback, activation, wrong_dpi };
    enum Recovery { intact, unplugged, read_failed, different_unit, external_edit };
    for (bool restoring : {false, true})
    for (auto stage : {before_commit, after_commit, readback, activation, wrong_dpi})
    for (auto recovery : {intact, unplugged, read_failed, different_unit, external_edit}) {
        FakeDevice device;
        FakeBackup backups;
        ConfigService service(device, backups);
        const auto base = device.state;
        auto target = base;
        target.sectors.at(1) = apply_patch(base, rate_patch());
        device.reconnect_fails = recovery == unplugged;
        device.on_write = [stage](FakeDevice& d, std::uint16_t sector, const Bytes& bytes) {
            if (stage != before_commit) d.state.sectors.at(sector) = bytes;
            if (stage == before_commit || stage == after_commit) throw Error(Errc::timeout, "commit timeout");
        };
        device.on_activate = [stage](FakeDevice&) {
            if (stage == activation) throw Error(Errc::disconnected, "activation interrupted");
        };
        device.on_read = [=](FakeDevice& d) {
            if (d.reconnects) {
                if (recovery == read_failed) throw Error(Errc::timeout, "reconnected but still asleep");
                if (recovery == different_unit) ++d.state.identity.unit_id.front();
                if (recovery == external_edit) {
                    d.state.sectors.at(2)[210] ^= 1;
                    seal(d.state.sectors.at(2));
                }
            } else if (stage == readback && d.writes) throw Error(Errc::timeout, "readback timeout");
            else if (stage == wrong_dpi && d.activations) d.state.current_dpi = 999;
        };
        const auto result = restoring ? service.restore(base, target, evidence(base), 1)
                                      : service.save(base, rate_patch(), evidence(base));
        const auto expected = recovery != intact ? SaveState::uncertain :
            stage == before_commit ? SaveState::failed : SaveState::persisted_activation_failed;
        if (result.state != expected || result.verified_snapshot || result.backup.empty() ||
            backups.calls != 1 || backups.saved != base || device.writes != 1 || device.reconnects != 1 ||
            device.activations != (stage == activation || stage == wrong_dpi ? 1u : 0u) ||
            device.state.sectors.at(1) != (stage == before_commit ? base : target).sectors.at(1))
            throw std::runtime_error(std::string(restoring ? "restore" : "save") + " stage=" +
                std::to_string(stage) + " recovery=" + std::to_string(recovery));
    }
}

void transaction_fault_tests(std::vector<Test>& tests) {
    tests.push_back({"a trial never overwrites a profile when the baseline selection is not restorable", [] {
        for (unsigned fault = 0; fault < 4; ++fault) {
            FakeDevice device;
            FakeBackup backups;
            auto original = device.state;
            if (fault == 0) original.active_sector = 3;
            if (fault == 1) original.dpi_index = 5;
            if (fault == 2) original.current_dpi = 1600;
            if (fault == 3) original.rate_ms = 8;
            device.state.sectors.at(1) = apply_patch(original, rate_patch());
            const auto trial = device.state;
            try { restore_acceptance_trial(device, backups, evidence(original), original, trial, 1); }
            catch (const Error&) {
                check(!device.writes && !device.activations && !backups.calls, "Original selection checked too late");
                continue;
            }
            throw std::runtime_error("Accepted an inconsistent acceptance baseline");
        }
    }});
    tests.push_back({"removing the active stage requires an explicit enabled replacement", [] {
        FakeDevice device;
        FakeBackup backups;
        ConfigService service(device, backups);
        device.state.dpi_index = 4;
        device.state.current_dpi = 4000;
        const auto base = device.state;
        Patch patch;
        patch.sector = 1;
        patch.dpi = profile_settings(base, 1).dpi;
        patch.dpi->values[4] = 0;
        rejects([&] { service.save(base, patch, evidence(base)); });
        rejects([&] { service.save(base, patch, evidence(base), false, 4); });
        check(!backups.calls && !device.writes && !device.activations, "Active stage deleted without a replacement");
        const auto result = service.save(base, patch, evidence(base), false, 0);
        check(result.state == SaveState::success && device.state.current_dpi == 800 &&
              device.state.dpi_index == 0 && device.writes == 1, "Active stage replacement failed");
    }});
    tests.push_back({"save and restore distinguish 50 interruption and reconnect combinations", check_interrupted_transactions});
    tests.push_back({"a lost directory reply is resolved only by a complete reconnect readback", [] {
        for (unsigned outcome = 0; outcome < 4; ++outcome) {
            FakeDevice device;
            FakeBackup backups;
            const auto base = device.state;
            device.on_write = [outcome](FakeDevice& d, std::uint16_t sector, const Bytes& page) {
                if (sector) { d.state.sectors.at(sector) = page; return; }
                if (outcome == 1) d.state.sectors.at(0)[10] = 1; // 只提交标志，原 CRC 已不再匹配。
                if (outcome >= 2) d.state.sectors.at(0) = page;
                if (outcome == 2) ++d.state.identity.unit_id.front();
                throw Error(Errc::timeout, "lost directory reply");
            };
            const auto result = ConfigService(device, backups).change_profile(base, evidence(base), 3, 1);
            const auto expected = outcome == 0 ? SaveState::failed :
                                  outcome == 3 ? SaveState::success : SaveState::uncertain;
            check(result.state == expected && result.verified_snapshot.has_value() == (outcome == 3) &&
                  result.inactive_profile_changed == (outcome == 0) &&
                  device.writes == 2 && !device.activations && device.reconnects == 1 &&
                  backups.saved == base && !result.backup.empty(), "Unsafe directory recovery");
        }
    }});
    tests.push_back({"partial restore, lost connection and failed backup require a new explicit recovery", [] {
        FakeDevice device;
        const auto original = device.state;
        const auto proof = evidence(original);
        const auto root = test_directory() / "repair";
        FileBackups files(root);
        ConfigService service(device, files);
        const auto saved = service.save(original, rate_patch(), proof);
        const auto edited = *saved.verified_snapshot;
        device.reconnect_fails = true;
        device.on_write = [](FakeDevice& d, std::uint16_t sector, const Bytes& page) {
            std::copy_n(page.begin(), 16, d.state.sectors.at(sector).begin());
            throw Error(Errc::disconnected, "first chunk only");
        };
        const auto partial = service.restore(edited, read_snapshot(saved.backup), proof, 1);
        const auto damaged = device.state;
        check(partial.state == SaveState::uncertain && !partial.verified_snapshot && recoverable_sector(damaged) == 1 &&
              read_snapshot(partial.backup) == edited && device.writes == 2 && device.activations == 1,
              "Incomplete restore was activated or lost its backup");
        device.on_write = {};
        device.reconnect_fails = false;
        device.reconnect();
        const auto fresh = device.read();
        // 使用真实备份文件作为目录障碍，恢复前备份失败不能改变损伤现场或覆盖原备份。
        FileBackups blocked(saved.backup);
        rejects([&] { ConfigService(device, blocked).restore(fresh, original, proof, 1); }, Errc::backup);
        check(device.state == damaged && device.writes == 2 && device.activations == 1, "Blocked repair ran");
        const auto fixed = service.restore(fresh, read_snapshot(saved.backup), proof, 1);
        check(fixed.state == SaveState::success && fixed.verified_snapshot == original &&
              read_snapshot(fixed.backup) == damaged && read_snapshot(saved.backup) == original &&
              read_snapshot(partial.backup) == edited && device.writes == 3 && device.activations == 2,
              "Explicit repair failed to preserve the three historical states");
    }});
    tests.push_back({"hardware trial cleanup verifies the original selection and never replays a lost restore", [] {
        FakeDevice device;
        FakeBackup backups;
        const auto original = device.state;
        const auto proof = evidence(original);
        device.state.sectors.at(1) = apply_patch(original, rate_patch());
        device.state.active_sector = 2;
        device.state.dpi_index = 2;
        device.state.current_dpi = 2400;
        const auto trial = device.state;
        device.on_write = [](FakeDevice& d, std::uint16_t sector, const Bytes& page) {
            d.state.sectors.at(sector) = page;
            throw Error(Errc::timeout, "lost confirmation");
        };
        rejects([&] { restore_acceptance_trial(device, backups, proof, original, trial, 1); }, Errc::protocol);
        check(device.writes == 1 && !device.activations && backups.saved == trial, "Lost restore retried");
        const auto final = restore_acceptance_trial(device, backups, proof, original, trial, 1);
        check(final == original && device.writes == 1 && device.activations == 1, "Baseline selection not restored");
    }});
    tests.push_back({"a matching external directory edit cannot turn a failed clone into success", [] {
        FakeDevice device;
        FakeBackup backups;
        const auto base = device.state;
        device.on_write = [](FakeDevice& d, std::uint16_t sector, const Bytes& page) {
            d.state.sectors.at(sector) = page;
            throw Error(Errc::timeout, "lost clone acknowledgement");
        };
        device.on_read = [](FakeDevice& d) {
            if (d.reconnects) set_profile_enabled(d.state, 3, true);
        };
        const auto result = ConfigService(device, backups).change_profile(base, evidence(base), 3, 1);
        check(result.state == SaveState::uncertain && !result.verified_snapshot && !result.backup.empty() &&
              device.writes == 1 && !device.activations, "Reported a directory change that was never submitted");
    }});
    tests.push_back({"acceptance cleanup cannot roll back external changes on the same or another profile", [] {
        for (const std::uint16_t sector : std::array<std::uint16_t, 2>{1, 2}) {
            FakeDevice device;
            FakeBackup backups;
            const auto original = device.state;
            device.state.sectors.at(1) = apply_patch(original, rate_patch());
            device.state.rate_ms = 2;
            const auto trial = device.state;
            device.state.sectors.at(sector)[149] ^= 1;
            seal(device.state.sectors.at(sector));
            const auto external = device.state;
            rejects([&] { restore_acceptance_trial(device, backups, evidence(original), original, trial, 1); },
                    Errc::conflict);
            check(!device.writes && !device.activations && !backups.calls && device.state == external,
                  "An unrelated edit was rolled back by the hardware test");
        }
    }});
    tests.push_back({"a conflict starting during the last preflight read blocks every first mutation", [] {
        for (unsigned operation = 0; operation < 4; ++operation) {
            FakeDevice device;
            FakeBackup backups;
            ConfigService service(device, backups);
            const auto base = device.state;
            const auto proof = evidence(base);
            auto backup = base;
            backup.sectors.at(1) = apply_patch(base, rate_patch());
            device.conflict = [&](unsigned) { return device.reads >= 2; };
            rejects([&] {
                switch (operation) {
                case 0: service.save(base, rate_patch(), proof); break;
                case 1: service.restore(base, backup, proof, 1); break;
                case 2: service.change_profile(base, proof, 3, 1); break;
                case 3: service.change_profile(base, proof, 1, {}); break;
                }
            }, Errc::conflict);
            check(backups.calls == 1 && backups.saved == base && device.state == base &&
                  !device.writes && !device.activations, "Device changed after a late conflict");
        }
    }});
    tests.push_back({"valid CRC does not authorize unsafe profile restore or fallback activation", [] {
        for (unsigned fault = 0; fault < 6; ++fault) {
            FakeDevice device;
            FakeBackup backups;
            ConfigService service(device, backups);
            const auto base = device.state;
            auto invalid = base;
            auto& page = invalid.sectors.at(2);
            switch (fault) {
            case 0: page[1] = 5; break;                  // 默认档越界
            case 1: page[3] = page[4] = 0; break;       // 默认档停用
            case 2: page[2] = 0xff; break;              // 支持 Shift 的设备引用无效档
            case 3: page[3] = 0x21; break;              // 801 DPI 不符合 50 的步长
            case 4: page[0] = 5; break;                 // 不支持 200 Hz
            case 5: page[32] = 0xff; break;             // 无普通左键
            }
            seal(page);
            rejects([&] { service.restore(base, invalid, evidence(base), 2); });
            device.state = invalid;
            rejects([&] { service.change_profile(invalid, evidence(base), 1, {}); });
            rejects([&] { switch_onboard_runtime(device, invalid, evidence(base), 2, {}); });
            check(!backups.calls && !device.writes && !device.activations, "Unsafe profile reached the device");
        }
    }});
    tests.push_back({"a matching page and slot cannot hide a wrong live DPI or report rate", [] {
        for (bool wrong_rate : {false, true}) {
            FakeDevice device;
            FakeBackup backups;
            const auto base = device.state;
            if (wrong_rate) device.state.rate_ms = 2;
            else device.state.current_dpi = 1600;
            ConfigService service(device, backups);
            Patch unchanged;
            unchanged.sector = 1;
            rejects([&] { service.save(base, unchanged, evidence(base), false, 0); }, Errc::protocol);
            rejects([&] { service.restore(base, base, evidence(base), 1); }, Errc::protocol);
            check(!backups.calls && !device.writes && !device.activations, "An invalid no-op changed the device");
        }
    }});
    tests.push_back({"save and restore stop if the running selection changes during the write", [] {
        for (bool restoring : {false, true}) for (unsigned change : {0u, 1u, 2u}) {
            FakeDevice device;
            FakeBackup backups;
            const auto base = device.state;
            auto target = base;
            target.sectors.at(1) = apply_patch(base, rate_patch());
            device.on_write = [change](FakeDevice& d, std::uint16_t sector, const Bytes& page) {
                d.state.sectors.at(sector) = page;
                if (change == 0) { d.state.mode = 2; d.state.active_sector = 0; }
                if (change == 1) d.state.active_sector = 2;
                if (change == 2) { d.state.dpi_index = 1; d.state.current_dpi = 1600; }
            };
            ConfigService service(device, backups);
            const auto result = restoring ? service.restore(base, target, evidence(base), 1)
                                          : service.save(base, rate_patch(), evidence(base));
            check(result.state == SaveState::persisted_activation_failed && !result.verified_snapshot &&
                  !result.backup.empty() && backups.saved == base && device.state.sectors == target.sectors &&
                  device.writes == 1 && !device.activations, "External selection was overwritten after readback");
        }
    }});
}
