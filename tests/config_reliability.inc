/**
 * 用六个位枚举回报率、DPI、按键是否编辑，以及 Shift 支持、离散 DPI 和目标配置。
 * 每组使用独立的随机种子填充未编辑字段。预期扇区直接写协议字节，避免从被测编码器生成答案。
 */
void check_generated_profile(std::uint8_t format, unsigned length, unsigned variant, unsigned seed) {
    std::mt19937 random(seed);
    const bool shift = (variant & 8) != 0;
    const std::uint16_t sector = variant & 32 ? 2 : 1;
    auto base = sample(length);
    base.identity.model_id = {0x40, 0x86, 0xc0, 0x90, 0, 0}; // 合成双模鼠标，不假定具体型号支持所有格式。
    base.identity.name = "Test mouse";
    const auto count = static_cast<std::uint8_t>(5 + random() % 12);
    base.caps.descriptor[1] = format;
    base.caps.descriptor[5] = count;
    base.caps.descriptor[9] = shift ? 10 : 2;
    if (variant & 16) {
        base.caps.dpi_values = {100, 800, 1600, 2400, 3200, 4000, 25600};
        base.caps.dpi_step = 0;
    }
    auto& page = base.sectors.at(sector);
    if (!shift) page[2] = 0xff;
    for (std::size_t i = 13; i < page.size() - 2; ++i)
        if (i < 32 || i >= 36) page[i] = static_cast<std::uint8_t>(random()); // 保留普通左键。
    seal(page);
    auto proof = evidence(base);
    EditorDraft draft(profile_settings(base, sector));
    auto expected = base.sectors;
    auto& target = expected.at(sector);
    if (variant & 1) {
        draft.rate_hz = 250;
        target[0] = 4;
    }
    if (variant & 2) {
        draft.dpi.values = {100, 0, 3200, 1600, 25600};
        draft.dpi.default_index = target[1] = 2;
        if (shift) draft.dpi.shift_index = target[2] = 4;
        constexpr std::uint8_t dpi[]{0x64,0, 0,0, 0x80,0x0c, 0x40,6, 0,0x64};
        std::copy(std::begin(dpi), std::end(dpi), target.begin() + 3);
    }
    if (variant & 4) {
        struct Binding { Action action; std::array<std::uint8_t, 4> bytes; };
        constexpr Binding bindings[]{
            {{ActionKind::mouse, 16}, {0x80, 1, 0x80, 0}}, {{ActionKind::key, 0xa4, 0xff}, {0x80, 2, 0xff, 0xa4}},
            {{ActionKind::media, 0xcd}, {0x80, 3, 0, 0xcd}}, {{ActionKind::special, 10}, {0x90, 10, 0, 0}},
            {{ActionKind::disabled}, {0xff, 0xff, 0xff, 0xff}}
        };
        const auto& binding = bindings[random() % std::size(bindings)];
        const auto slot = static_cast<unsigned>(1 + random() % (count - 1));
        proof.verified_buttons = {slot};
        proof.verified_actions = {binding.action};
        draft.set_binding(slot, binding.action);
        std::copy(binding.bytes.begin(), binding.bytes.end(), target.begin() + 32 + 4 * slot);
    }
    seal(target);
    FakeDevice device;
    device.state = base;
    FakeBackup backups;
    const auto result = ConfigService(device, backups).save(base, draft.patch(sector), proof, false, target[1]);
    const bool activate = target != page || sector != base.active_sector;
    check(result.state == (activate ? SaveState::success : SaveState::unchanged) &&
          device.state.sectors == expected && result.verified_snapshot == device.state &&
          device.state.active_sector == sector && device.state.dpi_index == target[1], "Incorrect draft round-trip");
    check(device.writes == (target != page) && device.activations == activate && backups.calls == activate &&
          (!activate || backups.saved == base), "Unexpected device mutation or wrong backup");
}

void config_reliability_tests(std::vector<Test>& tests) {
    tests.push_back({"generated profile saves preserve opaque data across formats 1-5 and both lengths", [] {
        for (std::uint8_t format = 1; format <= 5; ++format) for (auto length : {255u, 256u}) {
            for (unsigned variant = 0; variant < 64; ++variant) {
                const unsigned seed = 0x81000000u + format * 100000u + length * 100u + variant;
                try { check_generated_profile(format, length, variant, seed); }
                catch (const std::exception& e) {
                    throw std::runtime_error("format=" + std::to_string(format) + " length=" + std::to_string(length) +
                        " variant=" + std::to_string(variant) + " seed=" + std::to_string(seed) + ": " + e.what());
                }
            }
        }
    }});
    tests.push_back({"all report rate masks expose and encode exactly the permitted integer rates", [] {
        struct Rate { unsigned hz; std::uint8_t interval, flag; };
        constexpr Rate rates[]{{125,8,0x80}, {200,5,0x10}, {250,4,8}, {500,2,2}, {1000,1,1}};
        auto s = sample(255, 1);
        for (unsigned mask = 0; mask <= 255; ++mask) {
            s.caps.rate_mask = static_cast<std::uint8_t>(mask);
            std::vector<unsigned> offered;
            for (auto [hz, interval, flag] : rates) {
                auto patch = rate_patch();
                patch.rate_hz = hz;
                if (mask & flag) {
                    offered.push_back(hz);
                    auto expected = s.sectors.at(1);
                    expected[0] = interval;
                    seal(expected);
                    check(apply_patch(s, patch) == expected, "Wrong interval or collateral rate edit");
                } else rejects([&] { apply_patch(s, patch); });
            }
            check(supported_rates(s.caps) == offered, "Displayed rates differ from supported intervals");
        }
    }});
    tests.push_back({"agreement on invalid DPI capabilities cannot bypass runtime verification", [] {
        const std::vector<std::uint16_t> invalid[]{{}, {0, 25600}, {100, 0xe000}, {100, 0xe032}};
        for (const auto& values : invalid) {
            FakeDevice device;
            FakeBackup backups;
            device.state.caps.dpi_values = values;
            const auto base = device.state;
            check(profile_settings(base, 1).rate_hz == 1000, "Read-only profile inspection failed");
            // 即使两份捕获和当前读数一致，也不能让空列表跳过写后的 DPI 核对。
            const auto proof = evidence(base);
            rejects([&] { validate_captures(proof.wired, proof.second); }, Errc::unsupported);
            ConfigService service(device, backups);
            rejects([&] { service.save(base, rate_patch(), proof); }, Errc::unsupported);
            check(!backups.calls && !device.writes && !device.activations, "Invalid DPI list reached storage");
        }
    }});
    tests.push_back({"unknown mode cannot inherit consent to leave host mode", [] {
        for (auto mode : std::array<std::uint8_t, 3>{0, 3, 0xff}) {
            FakeDevice device;
            FakeBackup backups;
            const auto proof = evidence(device.state);
            device.state.mode = mode;
            device.state.active_sector = 0;
            const auto base = device.state;
            check(profile_settings(base, 1).rate_hz == 1000, "Unknown runtime mode blocked offline inspection");
            rejects([&] { validate_captures(proof.wired, base); }, Errc::unsupported);
            auto first = proof.wired;
            first.mode = mode;
            rejects([&] { validate_captures(first, proof.second); }, Errc::unsupported);
            ConfigService service(device, backups);
            rejects([&] { service.save(base, rate_patch(), proof, true); }, Errc::unsupported);
            rejects([&] { switch_onboard_runtime(device, base, proof, 1, {}, true); }, Errc::unsupported);
            check(!backups.calls && !device.writes && !device.activations, "Unknown mode triggered a state change");
        }
    }});
    tests.push_back({"directory edits reject corrupt or incomplete input without resealing", [] {
        auto reject_directory = [](Snapshot snapshot) {
            const auto original = snapshot;
            rejects([&] { set_profile_enabled(snapshot, 1, false); }, Errc::unsupported);
            check(snapshot == original, "Rejected edit mutated a directory");
        };
        auto s = sample();
        auto& directory = s.sectors.at(0);
        directory[101] ^= 1;
        reject_directory(s);
        directory[6] = 2;
        seal(directory);
        reject_directory(s);
        directory.resize(2); // 地址完整，但启用位及其后的目录内容缺失。
        reject_directory(s);
        s.sectors.erase(0);
        reject_directory(s);
    }});
    tests.push_back({"directory append keeps reserved bytes and every unrelated sector", [] {
        for (auto fill : std::array<std::uint8_t, 2>{0xff, 0}) {
            FakeDevice device;
            FakeBackup backups;
            auto& dir = device.state.sectors.at(0);
            // 已有条目和终止符的第四字节沿用设备自己的填充，终止符后也可能留有旧数据。
            dir[3] = dir[7] = dir[11] = fill;
            dir[8] = dir[9] = 0xff;
            seal(dir);
            const auto base = device.state;
            auto expected = base.sectors;
            expected.at(3) = expected.at(1);
            auto& next = expected.at(0);
            next[8] = 0; next[9] = 3; next[10] = 1;
            next[12] = next[13] = 0xff;
            seal(next);
            const auto result = ConfigService(device, backups).change_profile(base, evidence(base), 3, 1);
            check(result.state == SaveState::success && device.state.sectors == expected &&
                  result.verified_snapshot == device.state && backups.saved == base, "Append changed unrelated bytes");
        }
    }});
    tests.push_back({"identity gate does not merge two mice with the same missing unit ID", [] {
        const Bytes missing[]{{}, {1, 2, 3}, {0, 0, 0, 0}, {0xff, 0xff, 0xff, 0xff}, {0xff, 0, 0xff, 0}};
        for (const auto& unit : missing) {
            auto a = sample();
            a.identity.unit_id = unit;
            auto b = a;
            b.connection = Connection::wired;
            check(!same_device(a.identity, b.identity) && !same_save_baseline(a, b),
                  "Placeholder identity reused a device or draft");
            rejects([&] { validate_snapshot(a); }, Errc::unsupported);
        }
    }});
}
