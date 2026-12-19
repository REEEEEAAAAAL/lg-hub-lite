#include "language_preference.hpp"
#include "acceptance_trial.hpp"
#include "guide_window.hpp"
#include "guide_strings.hpp"
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <thread>

namespace lgh {
namespace {
constexpr UINT complete_message=WM_APP+31;
constexpr int apply_id=101,inspect_id=102,next_id=103,finish_id=104;
constexpr unsigned functional_cases=27;
enum class Kind { key,key_count,mouse,media,disabled,dpi,dpi_slots,dpi_restored,shift,profile,rate,settings };
enum class CycleStep { first, prepare_second, second };
struct Case {
    std::wstring title,guide;
    Kind kind;
    std::optional<Action> binding;
    unsigned rate=0,sector=1,start_dpi=3,expected_dpi=3,expected_profile=1;
    unsigned button_slot=9;
};
std::vector<Case> cases(UiLocale tr) {
    // 实机计划使用已核对的配置 1/2，以及上方和下方音量键的实体槽位。
    std::vector<Case> result{
        {tr(guide::singleKey),tr(guide::singleKeyHint),Kind::key,Action{ActionKind::key,0x73}},
        {tr(guide::shortcut),tr(guide::shortcutHint),Kind::key,Action{ActionKind::key,0x73,3}},
        {tr(guide::disabled),tr(guide::disabledHint),Kind::disabled,Action{ActionKind::disabled}},
        {tr(guide::mouseButton),tr(guide::mouseButtonHint),Kind::mouse,Action{ActionKind::mouse,5}}
    };
    for(auto [value,name]:std::vector<std::pair<unsigned,const wchar_t*>>{{0xb5,tr(guide::nextTrack)},{0xb6,tr(guide::prevTrack)},{0xb7,tr(guide::stop)},{0xcd,tr(guide::playPause)},{0xe2,tr(guide::mute)},{0xe9,tr(guide::volumeUp)},{0xea,tr(guide::volumeDown)}})
        result.push_back({std::wstring(tr(guide::mediaKey))+name,tr(guide::mediaHint),Kind::media,Action{ActionKind::media,static_cast<std::uint16_t>(value)}});
    result.push_back({tr(guide::dpiUp),tr(guide::dpiUpHint),Kind::dpi,Action{ActionKind::special,3},0,1,3,4});
    result.push_back({tr(guide::dpiDown),tr(guide::dpiDownHint),Kind::dpi,Action{ActionKind::special,4},0,1,3,2});
    result.push_back({tr(guide::dpiCycle),tr(guide::dpiCycleHint),Kind::dpi,Action{ActionKind::special,5},0,1,4,0});
    result.push_back({tr(guide::defaultDpi),tr(guide::defaultDpiHint),Kind::dpi,Action{ActionKind::special,6},0,1,0,3});
    result.push_back({tr(guide::removeStage),tr(guide::removeStageHint),Kind::dpi_slots,Action{ActionKind::special,5},0,1,3,0});
    result.push_back({tr(guide::holdShift),tr(guide::holdShiftHint),Kind::shift,Action{ActionKind::special,7}});
    result.push_back({tr(guide::nextProfile),tr(guide::nextProfileHint),Kind::profile,Action{ActionKind::special,8},0,1,3,3,2});
    result.push_back({tr(guide::prevProfile),tr(guide::prevProfileHint),Kind::profile,Action{ActionKind::special,9},0,2,2,3,1});
    result.push_back({tr(guide::cycleProfile),tr(guide::cycleProfileHint),Kind::profile,Action{ActionKind::special,10},0,1,3,3,2});
    for(unsigned hz:{125u,250u,500u,1000u})
        result.push_back({std::to_wstring(hz)+tr(guide::rateTest),tr(guide::rateHint),Kind::rate,{},hz});
    result.push_back({tr(guide::stageSettings),tr(guide::stageSettingsHint),Kind::settings,{}});
    result.push_back({tr(guide::directProfile),tr(guide::directProfileHint),Kind::profile,{},0,2,2,2,2});
    // 上方键在无线追踪中出现过一次轻点产生两个触发。用下方键独立复核配置流程。
    result.push_back({tr(guide::cycleRestored),tr(guide::lowerTapHint),Kind::dpi_restored,Action{ActionKind::special,5},0,1,3,4,1,10});
    result.push_back({tr(guide::fiveTrials),tr(guide::fiveTrialsHint),Kind::key_count,Action{ActionKind::key,0x73}});
    result.push_back({tr(guide::upperTap),tr(guide::upperTapHint),Kind::dpi_restored,Action{ActionKind::special,5},0,1,3,4});
    return result;
}
struct Outcome {
    std::optional<Snapshot> snapshot;
    std::string error;
    bool applied=false,restored=false,initial=false;
};
struct Session {
    HidCollection collection;
    std::uint8_t index;
    Evidence evidence;
    std::filesystem::path log_path;
    std::ofstream log;
    std::optional<Snapshot> baseline;
    std::optional<Snapshot> trial;
    UiLocale tr;
    std::vector<Case> tests=cases(tr);
    std::size_t current=0;
    HWND window=nullptr,text=nullptr,apply=nullptr,inspect=nullptr,next=nullptr,finish=nullptr;
    GuideFrame* frame=nullptr;
    std::wstring physical,status=tr(guide::initialBackup);
    std::jthread worker;
    std::map<HANDLE,bool> devices;
    std::map<HANDLE,Bytes> preparsed;
    bool busy=false,passed=false,active=false,close_requested=false,shift_down=false,shift_checked=false,key_down=false,key_released=false,unexpected=false;
    std::uint8_t modifiers=0,spy_feature=0,onboard_feature=0;
    bool spy_owned=false,restore_pending=false;
    unsigned pass_count=0,first_case=1,last_case=functional_cases,press_count=0;
    bool button_held=false,transition_failed=false;
    CycleStep cycle_step=CycleStep::first;
    Clock::time_point trace_start;
    unsigned key_trial=0,key_count_down=0,key_count_up=0,key_count_repeat=0;
    bool counting_held=false;
    std::optional<Clock::time_point> counting_down_time;
    std::optional<Clock::time_point> motion_start,last_motion;
    std::uint64_t motion_count=0;
    explicit Session(UiLocale locale,HidCollection c,std::uint8_t i,Evidence e,std::filesystem::path p)
        :collection(std::move(c)),index(i),evidence(std::move(e)),log_path(std::move(p)),tr(locale) {}
    const Case& test() const { return tests.at(current); }
    std::wstring cycle_key() const { return test().button_slot==10 ? tr(guide::lowerButton) : tr(guide::upperButton); }
    void write(const std::string& line) { log<<line<<'\n'<<std::flush; require(log.good(),"Cannot persist acceptance result"); }
    unsigned total() const { return last_case-first_case+1; }
    std::string trace_time() const {
        return " at_ms="+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-trace_start).count());
    }
    std::string runtime(const Snapshot& s) const {
        return "profile="+std::to_string(s.active_sector)+" slot="+std::to_string(s.dpi_index)+" dpi="+std::to_string(s.current_dpi);
    }
    /**
     * 首次读取失败可以重试。一旦本项开始，哪怕只开启过临时按键报告，也须先恢复。
     * 先判断 busy，避免在设备线程更新 trial 时读取它。按钮和已排队的命令共用此条件。
     */
    bool can_apply() const {
        return !busy && !active && !trial && !restore_pending && current<last_case;
    }
    void show() {
        std::wstring body=tr(guide::acceptanceHeading);
        if(current<last_case) {
            auto instructions=test().guide;
            if(test().kind==Kind::dpi_restored) {
                if(cycle_step==CycleStep::prepare_second) instructions=tr(guide::prepareSecondHint);
                if(cycle_step==CycleStep::second) instructions=tr(guide::tapOnce)+cycle_key()+tr(guide::releaseHint);
            }
            body+=tr(guide::caseNumber)+std::to_wstring(current+1)+L" / "+std::to_wstring(last_case)+tr(guide::caseTitle)+test().title+L"\r\n\r\n"+instructions;
            if(test().kind==Kind::dpi || test().kind==Kind::dpi_slots)
                body+=tr(guide::oneTapOnly);
            body+=tr(guide::restoreHint);
        }
        body+=L"\r\n\r\n"+status;
        SetWindowTextW(text,body.c_str());
        SetWindowTextW(apply,baseline ? tr(guide::apply) : tr(guide::wakeReload));
        EnableWindow(apply,can_apply());
        const bool automatic=current<last_case && (test().kind==Kind::key || test().kind==Kind::mouse || test().kind==Kind::media || test().kind==Kind::rate);
        const bool cycle=current<last_case && test().kind==Kind::dpi_restored;
        SetWindowTextW(inspect,cycle ? tr(guide::prepareSecond) : tr(guide::check));
        EnableWindow(inspect,!busy && active && !passed && !automatic &&
            (!cycle || (cycle_step==CycleStep::prepare_second && !transition_failed)));
        EnableWindow(next,!busy && passed);
        EnableWindow(finish,!busy);
    }
    void succeed(const std::string& detail) {
        if(passed) return;
        passed=true; ++pass_count;
        status=current+1==last_case ? tr(guide::passedLast) : tr(guide::passed);
        write("PASS case="+std::to_string(current)+" "+detail); show();
    }
    void launch(std::function<Outcome()> job) {
        require(!busy,"Acceptance I/O is already active");
        busy=true; show();
        worker=std::jthread([this,job=std::move(job)] {
            auto result=std::make_unique<Outcome>();
            try { *result=job(); } catch(const std::exception& e) { result->error=e.what(); }
            if(PostMessageW(window,complete_message,0,reinterpret_cast<LPARAM>(result.get()))) result.release();
        });
    }
    void initialize() {
        physical=physical_hid_device(collection.path);
        if(!log.is_open()) {
            require(!std::filesystem::exists(log_path),"Acceptance log already exists");
            log.open(log_path); require(log.good(),"Cannot create acceptance log");
            write("BEGIN native acceptance; only foreground input from selected physical USB device is evaluated");
            write("RANGE first_case="+std::to_string(first_case)+" last_case="+std::to_string(last_case)+"; only this range is counted in this run");
            // 记录实际进程令牌；沙箱之外运行不等同于以管理员权限运行。
            HANDLE token=nullptr;
            require(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)!=FALSE,"Cannot query process token");
            TOKEN_ELEVATION elevation{}; DWORD size=0;
            const bool queried=GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size)!=FALSE;
            CloseHandle(token); require(queried,"Cannot query process elevation");
            write(std::string("PROCESS elevated=")+(elevation.TokenIsElevated ? "yes":"no"));
        }
        launch([this] {
            HidDevice device(collection,index); require(!device.conflicts_running(),tr(guide::quitTools),Errc::conflict);
            auto snapshot=device.read(); evidence.validate_for(snapshot); require(snapshot.mode==1,tr(guide::requireOnboard));
            require(same_storage(evidence.wired,snapshot),tr(guide::verifyBaseline),Errc::conflict);
            validate_active_profile(snapshot);
            FileBackups backups(backup_directory()); auto path=backups.persist(snapshot);
            write("BASELINE_BACKUP "+path.filename().string());
            spy_feature=device.button_info().feature;
            Outcome r; r.snapshot=snapshot; r.initial=true; return r;
        });
    }
    void start() {
        active=false; passed=false; shift_down=false; shift_checked=false; key_down=false; key_released=false;
        modifiers=0; unexpected=false; motion_start.reset(); last_motion.reset(); motion_count=0;
        press_count=0; button_held=false; transition_failed=false;
        cycle_step=CycleStep::first; trace_start=Clock::now();
        key_trial=0; key_count_down=0; key_count_up=0; key_count_repeat=0; counting_held=false; counting_down_time.reset();
        status=tr(guide::applying);
        launch([this] {
            HidDevice device(collection,index); FileBackups backups(backup_directory()); ConfigService service(device,backups);
            auto initial=device.read();
            require(same_storage(*baseline,initial),tr(guide::restoreOriginal),Errc::conflict);
            const auto c=test();
            trial=std::move(initial);
            auto& fresh=*trial;
            auto record=[&](SaveResult saved) { fresh=verified_trial_result(std::move(saved)); };
            if(c.kind==Kind::shift || c.kind==Kind::settings || c.kind==Kind::dpi_slots || c.kind==Kind::dpi_restored) {
                Patch p; p.sector=1; DpiPatch dpi{};
                const auto& raw=baseline->sectors.at(1);
                for(unsigned i=0;i<5;++i) dpi.values[i]=static_cast<std::uint16_t>(raw[3+2*i]|(raw[4+2*i]<<8));
                dpi.default_index=c.kind==Kind::settings ? 2:3; dpi.shift_index=0;
                if(c.kind==Kind::settings) dpi.values[3]=3350;
                if(c.kind==Kind::dpi_slots || c.kind==Kind::dpi_restored) dpi.values[4]=0;
                p.dpi=dpi;
                // 删去末档的用例从第四档开始，即使用户刚好切到末档也显式指定替代档。
                record(service.save(fresh,p,evidence,false,dpi.default_index));
                if(c.kind==Kind::dpi_restored) {
                    record(service.restore(fresh,*baseline,evidence,1));
                    write("REGRESSION deleted last DPI slot then restored all five via production save/restore");
                }
            }
            if(c.binding) record(service.trial_binding(fresh,static_cast<std::uint16_t>(c.sector),c.button_slot,*c.binding,evidence));
            else if(c.kind==Kind::rate) { Patch p; p.sector=1; p.rate_hz=c.rate; record(service.save(fresh,p,evidence)); }
            else if(c.kind==Kind::profile) { Patch p; p.sector=static_cast<std::uint16_t>(c.sector); record(service.save(fresh,p,evidence)); }
            const auto start_dpi=c.kind==Kind::settings ? 2:c.start_dpi;
            if(fresh.active_sector!=c.sector || fresh.dpi_index!=start_dpi) {
                Patch p; p.sector=static_cast<std::uint16_t>(c.sector);
                record(service.save(fresh,p,evidence,false,static_cast<std::uint8_t>(start_dpi)));
            }
            require(fresh.active_sector==c.sector && fresh.dpi_index==start_dpi,tr(guide::wrongStart)+runtime(fresh));
            if(c.kind==Kind::dpi_restored) {
                onboard_feature=fresh.feature_indices.at(0x8100);
                spy_owned=true;
                device.set_button_reports(spy_feature,true);
                write("BUTTON_REPORTS enabled for cycle trace");
            }
            write("APPLIED case="+std::to_string(current)+" "+runtime(fresh)); Outcome r; r.snapshot=fresh; r.applied=true; return r;
        });
    }
    void read_result() {
        if(test().kind==Kind::key_count) {
            write("KEY_TRIAL trial="+std::to_string(key_trial+1)+" down="+std::to_string(key_count_down)+" up="+std::to_string(key_count_up)+" repeats="+std::to_string(key_count_repeat));
            if(key_count_down!=1 || key_count_up!=1 || key_count_repeat || counting_held) {
                status=tr(guide::pressCount)+std::to_wstring(key_count_down)+tr(guide::releaseCount)+std::to_wstring(key_count_up)+tr(guide::repeatCount)+std::to_wstring(key_count_repeat)+tr(guide::keepLog);
                show(); return;
            }
            if(++key_trial==5) { succeed("five manual clicks each produced exactly one F24 press/release"); return; }
            key_count_down=0; key_count_up=0; key_count_repeat=0; counting_down_time.reset();
            status=tr(guide::nextTrial)+std::to_wstring(key_trial+1)+tr(guide::trialHint);
            show(); return;
        }
        if(test().kind==Kind::disabled) {
            if(!unexpected) succeed("disabled: explicit confirmation of manual presses and no target output");
            else { status=tr(guide::unexpectedInput); show(); }
            return;
        }
        status=tr(guide::reading);
        launch([this] {
            HidDevice d(collection,index); Outcome r; r.snapshot=d.read();
            require(trial && same_storage(*trial,*r.snapshot),tr(guide::restoreOriginal),Errc::conflict);
            return r;
        });
    }
    void inspect_click() {
        if(!active || passed) return;
        if(test().kind!=Kind::dpi_restored) { read_result(); return; }
        if(cycle_step==CycleStep::prepare_second && !transition_failed) {
            cycle_step=CycleStep::second;
            write("ARM_SECOND"+trace_time());
            status=tr(guide::secondReady)+cycle_key()+tr(guide::endPeriod);
            show();
        }
    }
    void restore(bool closing) {
        close_requested=closing; active=false; restore_pending=true; status=tr(guide::restoring);
        launch([this] {
            HidDevice d(collection,index); FileBackups b(backup_directory());
            if(spy_owned) {
                // 配置发生冲突也要结束本轮临时报告，但不能操作接收器槽位上的另一只鼠标。
                require(same_device(baseline->identity,d.read().identity),tr(guide::restoreMismatch),Errc::conflict);
                d.set_button_reports(spy_feature,false);
                spy_owned=false;
                write("BUTTON_REPORTS disabled");
            }
            auto final=restore_acceptance_trial(d,b,evidence,*baseline,*trial,static_cast<std::uint16_t>(test().sector));
            write("RESTORED case="+std::to_string(current)); Outcome r; r.restored=true; r.snapshot=final; return r;
        });
    }
    void completed(std::unique_ptr<Outcome> result) {
        // 先等待设备任务结束，再更新 UI 状态，避免读取工作线程尚在构造的结果。
        if(worker.joinable()) worker.join();
        busy=false;
        if(!result->error.empty()) {
            write("ERROR case="+std::to_string(current)+" "+result->error);
            int size=MultiByteToWideChar(CP_UTF8,0,result->error.c_str(),-1,nullptr,0);
            std::wstring message(static_cast<std::size_t>(std::max(size,1)),L'\0');
            if(size) {
                MultiByteToWideChar(CP_UTF8,0,result->error.c_str(),-1,message.data(),size);
                message.resize(static_cast<std::size_t>(size-1));
            } else message=tr(guide::errorDetails);
            status=tr(guide::incomplete)+message+tr(trial ? guide::finishTrial : guide::wakeRetry);
            active=false; close_requested=false; show(); return;
        }
        if(result->initial) { baseline=*result->snapshot; status=tr(guide::baselineSaved); }
        else if(result->restored) {
            active=false; restore_pending=false; trial.reset();
            if(close_requested) { write("END passed="+std::to_string(pass_count)+"/"+std::to_string(total())+" restored=yes"); DestroyWindow(window); return; }
            ++current; passed=false;
            if(current==last_case) { status=tr(guide::allDone); }
            else status=tr(guide::restored);
        } else if(result->applied) {
            active=true; status=tr(guide::applied);
        } else {
            const auto& actual=*result->snapshot; const auto& c=test();
            // spy 通知可能未启用；零仅表示没收到通知，不作为实际按键次数的证明。
            write("OBSERVED case="+std::to_string(current)+" "+runtime(actual)+" spy_presses="+std::to_string(press_count));
            bool ok=false;
            if(c.kind==Kind::dpi || c.kind==Kind::dpi_slots || c.kind==Kind::dpi_restored) {
                const auto& raw=actual.sectors.at(static_cast<std::uint16_t>(c.sector));
                const bool second=cycle_step==CycleStep::second;
                const auto expected_slot=c.kind==Kind::dpi_restored && second ? 0:c.expected_dpi;
                const auto offset=3+2*expected_slot;
                const auto expected=static_cast<unsigned>(raw[offset]|(raw[offset+1]<<8));
                const bool one_press=c.kind==Kind::dpi_restored ? (press_count==(second ? 2u:1u) && !button_held) : press_count<=1;
                ok=actual.mode==1 && actual.active_sector==c.sector && actual.dpi_index==expected_slot && actual.current_dpi==expected && one_press;
                // 一次转换失败后保留失败，后续补按到目标也不能覆盖本轮结果。
                if(!ok && !transition_failed) write("FAIL_TRANSITION case="+std::to_string(current));
                transition_failed|=!ok; ok=ok && !transition_failed;
                if(ok && c.kind==Kind::dpi_restored && !second) {
                    cycle_step=CycleStep::prepare_second;
                    write("REGRESSION last DPI slot participates again");
                    status=tr(guide::lastStage);
                    show(); if(close_requested) PostMessageW(window,WM_CLOSE,0,0); return;
                }
            }
            if(c.kind==Kind::profile) ok=actual.active_sector==c.expected_profile;
            if(c.kind==Kind::settings) {
                const auto& raw=actual.sectors.at(1); ok=raw[1]==2 && raw[2]==0 && actual.dpi_index==2 && actual.current_dpi==2000 &&
                    static_cast<unsigned>(raw[9]|(raw[10]<<8))==3350;
            }
            if(c.kind==Kind::shift) {
                if(!shift_checked) {
                    ok=actual.current_dpi==800;
                    if(ok) {
                        shift_checked=true; status=tr(guide::shiftHeld);
                        show(); if(close_requested) PostMessageW(window,WM_CLOSE,0,0); return;
                    }
                } else ok=actual.current_dpi==3300;
            }
            if(ok) {
                succeed("runtime state verified");
                if(close_requested) PostMessageW(window,WM_CLOSE,0,0);
                return;
            }
            status=tr(guide::observedStage)+std::to_wstring(actual.dpi_index)+tr(guide::separator)+std::to_wstring(actual.current_dpi)+tr(guide::dpiEnd);
            status+=tr(guide::unexpectedState);
        }
        show();
        if(close_requested) PostMessageW(window,WM_CLOSE,0,0);
    }
    bool selected(HANDLE device) {
        if(!device) return false;
        if(auto found=devices.find(device);found!=devices.end()) return found->second;
        UINT size=0; GetRawInputDeviceInfoW(device,RIDI_DEVICENAME,nullptr,&size);
        if(!size || size>4096) return devices[device]=false;
        std::wstring path(size,L'\0');
        if(GetRawInputDeviceInfoW(device,RIDI_DEVICENAME,path.data(),&size)==static_cast<UINT>(-1)) return devices[device]=false;
        path.resize(wcslen(path.c_str()));
        try { return devices[device]=physical_hid_device(path)==physical; }
        catch(const Error&) { return devices[device]=false; }
    }
    void input(HRAWINPUT handle) {
        if(GetForegroundWindow()!=window || !active || passed || current>=last_case) return;
        UINT size=0;
        if(GetRawInputData(handle,RID_INPUT,nullptr,&size,sizeof(RAWINPUTHEADER))!=0 || size>65536 || size<sizeof(RAWINPUTHEADER)) return;
        Bytes bytes(size);
        if(GetRawInputData(handle,RID_INPUT,bytes.data(),&size,sizeof(RAWINPUTHEADER))!=size) return;
        const auto& raw=*reinterpret_cast<const RAWINPUT*>(bytes.data());
        if(!selected(raw.header.hDevice)) return;
        const auto& c=test();
        if(raw.header.dwType==RIM_TYPEKEYBOARD) {
            const auto& k=raw.data.keyboard; bool down=(k.Flags&RI_KEY_BREAK)==0;
            if(c.kind==Kind::key_count && k.VKey==VK_F24) {
                // 不在首次释放时自动通过，保留稍后出现的第二次触发和长按重复报告。
                if(down) {
                    if(counting_held) ++key_count_repeat;
                    else { ++key_count_down; counting_held=true; counting_down_time=Clock::now(); }
                    write("KEY_DOWN trial="+std::to_string(key_trial+1)+" count="+std::to_string(key_count_down)+" repeats="+std::to_string(key_count_repeat));
                } else {
                    ++key_count_up; counting_held=false;
                    const auto ms=counting_down_time ? std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-*counting_down_time).count():-1;
                    write("KEY_UP trial="+std::to_string(key_trial+1)+" count="+std::to_string(key_count_up)+" held_ms="+std::to_string(ms));
                }
            }
            unsigned bit=0;
            if(k.VKey==VK_CONTROL || k.VKey==VK_LCONTROL || k.VKey==VK_RCONTROL) bit=(k.Flags&RI_KEY_E0) ? 16:1;
            if(k.VKey==VK_SHIFT || k.VKey==VK_LSHIFT || k.VKey==VK_RSHIFT) bit=k.MakeCode==0x36 ? 32:2;
            if(bit) { if(down) modifiers|=static_cast<std::uint8_t>(bit); else modifiers&=static_cast<std::uint8_t>(~bit); }
            if(c.kind==Kind::key && k.VKey==VK_F24) {
                if(down && modifiers==c.binding->modifiers) key_down=true;
                if(!down && key_down) key_released=true;
            }
            if(c.kind==Kind::key && key_released && modifiers==0) succeed("selected-device F24 press/release and modifier state verified");
            if(c.kind==Kind::media && down) {
                unsigned usage=0;
                switch(k.VKey) {
                case VK_MEDIA_NEXT_TRACK: usage=0xb5;break; case VK_MEDIA_PREV_TRACK:usage=0xb6;break;
                case VK_MEDIA_STOP:usage=0xb7;break;case VK_MEDIA_PLAY_PAUSE:usage=0xcd;break;
                case VK_VOLUME_MUTE:usage=0xe2;break;case VK_VOLUME_UP:usage=0xe9;break;case VK_VOLUME_DOWN:usage=0xea;break;
                }
                if(usage==c.binding->value) succeed("selected-device media virtual key usage="+std::to_string(usage));
            }
            if(c.kind==Kind::disabled && down) unexpected=true;
        } else if(raw.header.dwType==RIM_TYPEMOUSE) {
            const auto& m=raw.data.mouse;
            if(c.kind==Kind::mouse && (m.usButtonFlags&RI_MOUSE_BUTTON_5_UP)) succeed("selected-device mouse button 5 release verified");
            if(c.kind==Kind::rate && (m.lLastX || m.lLastY)) {
                auto now=Clock::now();
                if(!last_motion || now-*last_motion>std::chrono::milliseconds(50)) { motion_start=now; motion_count=0; }
                last_motion=now; ++motion_count;
                auto seconds=std::chrono::duration<double>(now-*motion_start).count();
                if(seconds>=5) {
                    double hz=static_cast<double>(motion_count-1)/seconds;
                    write("MEASURE rate="+std::to_string(c.rate)+" observed_hz="+std::to_string(hz)+" samples="+std::to_string(motion_count));
                    if(hz>=c.rate*0.8 && hz<=c.rate*1.2) succeed("foreground Raw Input sample frequency="+std::to_string(hz));
                    else { status=tr(guide::observedRate)+std::to_wstring(static_cast<unsigned>(hz))+tr(guide::rateOutside); motion_start.reset();last_motion.reset();show(); }
                }
            }
        } else if(raw.header.dwType==RIM_TYPEHID) {
            const auto& hid=raw.data.hid;
            auto header=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
            if(header>bytes.size() || hid.dwSizeHid==0 || static_cast<std::uint64_t>(hid.dwCount)*hid.dwSizeHid>bytes.size()-header) return;
            for(DWORD i=0;i<hid.dwCount;++i) {
                auto report=std::span<const std::uint8_t>(hid.bRawData+i*hid.dwSizeHid,hid.dwSizeHid);
                if(c.kind==Kind::dpi_restored && report.size()>=5 && (report[0]==0x10 || report[0]==0x11) &&
                   report[1]==index && report[2]==onboard_feature && report[3]==0x10)
                    write("DPI_EVENT slot="+std::to_string(report[4])+trace_time());
                if(auto held=decode_button_event(report,index,spy_feature,11)) {
                    const bool down=(*held&(1u<<c.button_slot))!=0;
                    const bool released=!down && button_held;
                    if(down && !button_held) {
                        ++press_count;
                        write("PRESS case="+std::to_string(current)+" count="+std::to_string(press_count)+trace_time());
                    }
                    button_held=down;
                    if(released && c.kind==Kind::dpi_restored) {
                        write("RELEASE count="+std::to_string(press_count)+trace_time());
                        if(cycle_step==CycleStep::prepare_second && !transition_failed) {
                            transition_failed=true;
                            write("FAIL_TRANSITION second press before arming");
                            status=tr(guide::extraPress);
                            show();
                        } else if(!busy && !transition_failed) read_result();
                    }
                }
                if(c.kind==Kind::shift) {
                    auto held=decode_button_event(report,index,spy_feature,11);
                    if(held) {
                        bool previous=shift_down; shift_down=(*held&0x200)!=0;
                        if(!busy && ((!previous && shift_down && !shift_checked) || (previous && !shift_down && shift_checked))) read_result();
                    }
                }
                if(c.kind!=Kind::media && c.kind!=Kind::disabled) continue;
                auto& parsed=preparsed[raw.header.hDevice];
                if(parsed.empty()) {
                    UINT n=0; GetRawInputDeviceInfoW(raw.header.hDevice,RIDI_PREPARSEDDATA,nullptr,&n);
                    if(!n || n>65536) continue;
                    parsed.resize(n);
                    if(GetRawInputDeviceInfoW(raw.header.hDevice,RIDI_PREPARSEDDATA,parsed.data(),&n)==static_cast<UINT>(-1)) { parsed.clear(); continue; }
                }
                auto pp=reinterpret_cast<PHIDP_PREPARSED_DATA>(parsed.data());
                ULONG count=HidP_MaxUsageListLength(HidP_Input,0,pp);
                if(!count || count>1024) continue;
                std::vector<USAGE_AND_PAGE> usages(count);
                if(HidP_GetUsagesEx(HidP_Input,0,usages.data(),&count,pp,reinterpret_cast<PCHAR>(const_cast<std::uint8_t*>(report.data())),static_cast<ULONG>(report.size()))!=HIDP_STATUS_SUCCESS) continue;
                for(ULONG j=0;j<count;++j) if(usages[j].UsagePage==0x0c) {
                    if(c.kind==Kind::media && usages[j].Usage==c.binding->value) succeed("selected-device consumer usage="+std::to_string(usages[j].Usage));
                    if(c.kind==Kind::disabled) unexpected=true;
                }
            }
        }
    }
};
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM w,LPARAM l) {
    auto* session=reinterpret_cast<Session*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE) {
        session=static_cast<Session*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(session)); session->window=window;
    }
    if(!session) return DefWindowProcW(window,message,w,l);
    try {
        switch(message) {
        case WM_COMMAND:
            if(LOWORD(w)==apply_id && session->can_apply()) { if(session->baseline) session->start(); else session->initialize(); }
            if(LOWORD(w)==inspect_id && !session->busy) session->inspect_click();
            if(LOWORD(w)==next_id && session->passed && !session->busy) session->restore(false);
            if(LOWORD(w)==finish_id && !session->busy) {
                if(session->trial) session->restore(true);
                else SendMessageW(window,WM_CLOSE,0,0);
            }
            return 0;
        case complete_message: session->completed(std::unique_ptr<Outcome>(reinterpret_cast<Outcome*>(l))); return 0;
        case WM_DPICHANGED: if(session->frame) session->frame->handle_dpi_changed(w,l); return 0;
        case WM_INPUT: session->input(reinterpret_cast<HRAWINPUT>(l)); return DefWindowProcW(window,message,w,l);
        case WM_APPCOMMAND: return TRUE; // 测试窗口消费媒体命令，避免转交其他应用；只以原始 HID 报告判定通过。
        case WM_CLOSE:
            if(session->busy) { session->close_requested=true; return 0; }
            // 恢复被外部修改或断连阻止时，关闭窗口不再隐式重试写入。
            if(session->restore_pending) {
                if(MessageBoxW(window,session->tr(guide::exitUnrestored),session->tr(guide::acceptanceTitle),
                               MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES) {
                    session->write("END restored=no");
                    DestroyWindow(window);
                }
                return 0;
            }
            if(session->trial) { session->restore(true); return 0; }
            session->write("END passed="+std::to_string(session->pass_count)+"/"+std::to_string(session->total())+" restored=yes");
            DestroyWindow(window); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } catch(const std::exception& e) {
        session->status=session->tr(guide::stepError); session->show();
        if(session->log.good()) session->write(std::string("ERROR ")+e.what());
        return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
}
int run_acceptance(const HidCollection& collection,std::uint8_t index,const Evidence& evidence,const std::filesystem::path& log,unsigned first_case,unsigned last_case) {
    // 此套用例使用该型号的音量键位置及原始配置，其他型号需要单独的实机步骤。
    const UiLocale tr{preferred_language()};
    require(mouse_model(evidence.wired.identity) == mouse_model(0xc098),
            tr(guide::modelRequired), Errc::unsupported);
    Session session(tr,collection,index,evidence,log);
    if(!last_case) last_case=std::max(first_case,functional_cases);
    require(first_case>=1 && first_case<=last_case && last_case<=session.tests.size(),"Invalid acceptance range");
    session.first_case=first_case; session.last_case=last_case; session.current=first_case-1;
    GuideFrame frame(L"LGHubLiteAcceptance", tr(guide::acceptanceTitle), procedure, &session,
                     {tr(guide::apply), tr(guide::check), tr(guide::next), tr(guide::restoreFinish)});
    session.frame = &frame;
    auto window = frame.window;
    session.text = frame.text;
    session.apply = frame.buttons[0]; session.inspect = frame.buttons[1];
    session.next = frame.buttons[2]; session.finish = frame.buttons[3];
    // 仅向本前台测试窗口注册输入；不设置 INPUTSINK，不安装全局钩子，也不保存键盘文本。
    std::array<RAWINPUTDEVICE,5> devices{{{1,2,0,window},{1,6,0,window},{0x0c,1,0,window},{0xff00,1,0,window},{0xff00,2,0,window}}};
    require(RegisterRawInputDevices(devices.data(),static_cast<UINT>(devices.size()),sizeof(RAWINPUTDEVICE))!=FALSE,"Cannot register foreground raw input");
    ShowWindow(window,SW_SHOW); SetForegroundWindow(window); session.show(); session.initialize();
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0) {
        frame.dispatch(message);
    }
    if(session.worker.joinable()) session.worker.join();
    return session.pass_count==session.total() && !session.trial ? 0:1;
}
}
