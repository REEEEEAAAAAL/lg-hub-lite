#include "lgh/windows.hpp"
#include <iostream>

namespace lgh {
/** 诊断命令独占的控制台输出。图形配置程序不需要链接这段限时监听与输出代码。 */
void HidDevice::observe_buttons(unsigned seconds) {
    require(seconds>0 && seconds<=60,"Observation duration must be 1..60 seconds");
    const auto info=button_info();
    std::cout << "0x8110 feature=" << unsigned(info.feature) << " count=" << unsigned(info.count) << " host map:";
    for(auto value:info.host_mapping) std::cout << ' ' << unsigned(value);
    std::cout << "\nPassive observation: no spy start/stop, mode or mapping changes.\n"
              << "Spy bit indexes are unverified; do not equate them with onboard slots.\n" << std::flush;
    const auto start=Clock::now(), deadline=start+std::chrono::seconds(seconds);
    const std::atomic_bool stop{false};
    std::optional<std::uint16_t> previous;
    unsigned events=0;
    while(Clock::now()<deadline) {
        Bytes report;
        try { report=transport_->receive(deadline,stop); }
        catch(const Error& e) { if(e.code==Errc::timeout) break; throw; }
        auto bits=decode_button_event(report,index_,info.feature,info.count);
        if(!bits || (previous && *previous==*bits)) continue;
        auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
        std::cout << ms << "ms held=0x" << std::hex << *bits << std::dec << " spy bits:";
        for(unsigned i=0;i<info.count;++i) if(*bits&(1u<<i)) std::cout << ' ' << i;
        std::cout << '\n' << std::flush;
        previous=bits; ++events;
    }
    std::cout << "Observation ended: " << events << " state transitions.\n";
    if(!events) std::cout << "No passive events received; physical mapping remains unverified.\n";
    // 本方法在命令结束前使用；调用方随后销毁会话，不能继续使用已超时的接收队列。
    protocol_.reset(); transport_.reset(); onboard_=0;
}
}
