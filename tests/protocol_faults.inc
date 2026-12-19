void protocol_fault_tests(std::vector<Test>& tests) {
    tests.push_back({"HID++ expired requests are rejected before preparing or sending a write", [] {
        for (int ms : {0, -1}) {
            FakeTransport t;
            Protocol p(t, 1);
            rejects([&] { p.call(9, 8, {}, std::chrono::milliseconds(ms)); }, Errc::timeout);
            check(!t.input_prepared && !t.sends, "Expired request reached the transport");
        }
        FakeTransport t;
        Protocol p(t, 1);
        rejects([&] { p.call(9, 8, {}, std::chrono::milliseconds::max()); });
        check(!t.input_prepared && !t.sends, "Overflowing timeout reached the transport");
    }});
    tests.push_back({"HID++ cancellation while preparing input prevents a write", [] {
        struct CancelOnPrepare : FakeTransport {
            std::atomic_bool stop{false};
            void prepare_receive() override {
                FakeTransport::prepare_receive();
                stop = true;
            }
        } t;
        Protocol p(t, 1);
        rejects([&] { p.call(9, 8, {}, std::chrono::seconds(1), &t.stop); }, Errc::cancelled);
        check(t.input_prepared && !t.sends, "Cancellation during prepare still sent a write");
    }});
    tests.push_back({"button observation honours cancellation before and during report activation", [] {
        for (bool cancelled_at_start : {false, true}) {
            FakeTransport t;
            Protocol p(t, 1);
            std::atomic_bool cancel{cancelled_at_start};
            bool prompted = false;
            t.on_send = [&](const Bytes& request) {
                check((request.at(3) >> 4) == t.sends, "Expected one start followed by one stop");
                cancel = true;
                t.responses.push_back(t.response());
            };
            rejects([&] {
                p.observe_button({10, 6, {}}, 1, true, [&] { prompted = true; }, cancel);
            }, Errc::cancelled);
            check(!prompted && t.sends == (cancelled_at_start ? 0u : 2u),
                  "Cancelled observation prompted or left reporting active");
        }
    }});
    tests.push_back({"sector reads reject contradictory overlapping bytes even if the last block would repair the CRC", [] {
        const auto page = sample().sectors.at(1);
        FakeTransport t;
        Protocol p(t, 1);
        t.on_send = [&](const Bytes& request) {
            const auto offset = be16(request, 6);
            auto reply = t.response();
            std::copy_n(page.begin() + offset, 16, reply.begin() + 4);
            // 255 字节扇区第 239 字节会被读到两次。末块的正确副本不能掩盖前一块已读错。
            if (offset == 224) reply.back() ^= 1;
            t.responses.push_back(reply);
        };
        rejects([&] { read_memory_sector(p, 9, 1, 255); }, Errc::protocol);
        check(t.sends == 16, "Inconsistent sector was retried");
    }});
    tests.push_back({"interrupted sector writes stop at every command and never consume a late acknowledgement", [] {
        enum class Fault { timeout, unknown_device, refused, send_error, partial_ack, partial_error };
        // 分别走接收器的配置页和直连的目录页，覆盖开始、16 个数据块及提交。
        for (const auto length : {255u, 256u}) {
            const std::uint8_t device = length == 255 ? 1 : 0xff;
            const std::uint16_t sector = length == 255 ? 1 : 0;
            const auto page = sample(length).sectors.at(sector);
            for (const auto fault : {Fault::timeout, Fault::unknown_device, Fault::refused, Fault::send_error,
                                     Fault::partial_ack, Fault::partial_error}) {
                for (unsigned step = 1; step <= 18; ++step) {
                    FakeTransport t;
                    Protocol p(t, device);
                    t.on_send = [&](const Bytes& r) {
                        check(r.at(1) == device && r.at(2) == 9 &&
                              (r.at(3) >> 4) == (t.sends == 1 ? 6 : t.sends == 18 ? 8 : 7), "Wrong write sequence");
                        if (t.sends == 1)
                            check(be16(r, 4) == sector && be16(r, 6) == 0 && be16(r, 8) == length, "Wrong write extent");
                        if (t.sends == step) {
                            if (fault == Fault::timeout) return;
                            if (fault == Fault::send_error) throw Error(Errc::io, "Partial send");
                            if (fault == Fault::unknown_device)
                                t.responses.push_back({0x10, device, 0x8f, r[2], r[3], 8, 0});
                            if (fault == Fault::refused) {
                                Bytes error{0x11, device, 0xff, r[2], r[3], 2};
                                error.resize(20);
                                t.responses.push_back(error);
                            }
                            if (fault == Fault::partial_ack) t.responses.emplace_back(r.begin(), r.begin() + 4);
                            if (fault == Fault::partial_error) t.responses.push_back({0x10, device, 0x8f, r[2], r[3]});
                        }
                        t.responses.push_back(t.response());
                    };
                    const auto code = fault == Fault::timeout ? Errc::timeout :
                                      fault == Fault::send_error ? Errc::io :
                                      fault == Fault::unknown_device ? Errc::disconnected : Errc::protocol;
                    try {
                        rejects([&] { write_memory_sector(p, 9, sector, page); }, code);
                        // 明确拒绝属于已完成的命令，其他错误均要求新会话。
                        if (fault != Fault::refused) rejects([&] { p.call(9, 8); }, Errc::disconnected);
                        check(t.sends == step, "Command retried or write continued");
                    } catch (const std::exception& e) {
                        throw std::runtime_error("length=" + std::to_string(length) + " step=" + std::to_string(step) +
                            " fault=" + std::to_string(static_cast<int>(fault)) + ": " + e.what());
                    }
                }
            }
        }
    }});
}
