// SPDX-License-Identifier: GPL-2.0-or-later
// Experimental full E2E516 startup with the existing shared native presenter.
// This is not the completed SDL/deko handoff; see the integration report.
#include "native_rangers_interface.hpp"
#include "native_loop_switch.hpp"
#include "platform_switch.hpp"
#include "rangers_host_callbacks.hpp"
#include "ec_file_adapter.hpp"
#include "user_root.hpp"
#include "e2e515_perf.hpp"
#include "units/Rangers.hpp"
#include "units/Robot.hpp"
#include "units/GR_Main.hpp"
#include <switch.h>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#ifndef MATRIXGAME_E2E516_VERSION
#define MATRIXGAME_E2E516_VERSION 30
#endif
#define SRHD_STRING_IMPL(token) #token
#define SRHD_STRING(token) SRHD_STRING_IMPL(token)
#ifdef MATRIXGAME_INTEGRATED_BATTLE_AB
extern "C" char* fake_heap_start;
extern "C" char* fake_heap_end;
#endif

namespace mg=srhd_awa::matrixgame;
namespace p=mg::platform3g;
namespace platform=srhd_awa::platform;
namespace { mg::NativeRangersInterface* bridge{}; }
extern "C" void __real__ZN5Robot22InitializeRobotRuntimeEv();
extern "C" void __wrap__ZN5Robot22InitializeRobotRuntimeEv(){
    __real__ZN5Robot22InitializeRobotRuntimeEv();
    if(!bridge)throw std::logic_error("E2E516 native Robot bridge absent");
    if(!GR_Main::IsInstallFeatureEnabled(pas::WideString(u"Robot")))return;
    if(Robot::RobotInterface || Robot::RobotModule)
        throw std::logic_error("E2E516 Robot runtime already owns a module");
    bridge->Install(mg::MakeRangersHostCallbacks());
    std::puts("E2E516: native Robot interface installed");
}

int main([[maybe_unused]] int argc,[[maybe_unused]] char** argv){
    try {
        if(appletGetAppletType()!=AppletType_Application && appletGetAppletType()!=AppletType_SystemApplication)
            throw std::runtime_error("application mode required");
        if(!serviceIsActive(hidGetServiceSession()) || !hidGetSharedmemAddr())
            throw std::runtime_error("libnx HID service required");
        hidInitializeNpad();
        const HidNpadIdType ids[]{HidNpadIdType_No1,HidNpadIdType_Handheld};
        p::CheckDeviceResult(static_cast<p::DeviceResult>(hidSetSupportedNpadIdType(ids,2)),"Npad player IDs");
        p::CheckDeviceResult(static_cast<p::DeviceResult>(hidSetSupportedNpadStyleSet(HidNpadStyleSet_NpadFullCtrl)),"Npad styles");
        p::CheckDeviceResult(static_cast<p::DeviceResult>(appletSetAppletWindowVisibility(true)),"applet visibility");
        constexpr auto game="sdmc:/switch/space-rangers-hd-a-war-apart/game";
        // A fresh isolated profile preserves any empty CFG.TXT left by the
        // previous std::filesystem::copy_file failure, without replacing it.
        constexpr auto user="sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v30";
        platform::ec_file::SetGameRoot(game);platform::ec_file::SetUserRoot(user);
        if(!platform::user_root::EnsureLayout())throw std::runtime_error("isolated user layout unavailable");
        constexpr auto log_root="sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v"
            SRHD_STRING(MATRIXGAME_E2E516_VERSION);
        const auto logs=std::filesystem::path(log_root)/"logs";
        std::error_code error;
        std::filesystem::create_directories(logs,error);
        if(error || !std::freopen((logs/"stdout.log").c_str(),"a",stdout) ||
           !std::freopen((logs/"stderr.log").c_str(),"a",stderr))
            throw std::runtime_error("isolated log files unavailable");
        std::setvbuf(stdout,nullptr,_IONBF,0);std::setvbuf(stderr,nullptr,_IONBF,0);
        std::filesystem::current_path(game,error);
        if(error)throw std::runtime_error("game directory unavailable");
#ifndef MATRIXGAME_FIXED_PRESET_NO_PERF_WRITER
        platform::perf515::SetDefaultMode(2);
        platform::perf515::Session performance(log_root);
#else
        // The fixed A/B pair uses the direct MATRIX_GPU and UI_PERF logs.
        // Atmosphere's v30-B crash report pointed to the background SD writer.
        std::fputs("E2E516 fixed preset: background perf writer disabled\n", stderr);
#endif
        p::SwitchDisplay display;p::SwitchWindow window(display.NativeWindow(),true,&display);p::DekoDevice device(window);
        mg::NativeGameOptions options{window,device};options.draw_sink=&device;
        options.resource_root=L"sdmc:/switch/space-rangers-hd-a-war-apart/game";
        options.output_root=L"sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v30/runtime/matrixgame";
        mg::NativeRangersInterface native(options);
        int battle_mask=-1;
#ifdef MATRIXGAME_INTEGRATED_BATTLE_AB
#if MATRIXGAME_E2E516_VERSION >= 35
        constexpr int version=MATRIXGAME_E2E516_VERSION;
        battle_mask=version>=43?33554303:version==42?16777087:version==41?8388479:version==40?4194175:version==39?2097023:version==38?524159:version==37?130943:version==36?32639:3967;
        if(auto* config=std::fopen((std::filesystem::path(log_root)/"gpu-baseline.txt").c_str(),"r")){
            if(std::fgetc(config)=='1')battle_mask=version>=43?16777087:version==42?8388479:version==41?4194175:version==40?2097023:version==39?524159:version==38?130943:version==37?32639:version==36?3967:895;
            std::fclose(config);
        }
#else
        std::string_view name=argc>0 && argv && argv[0]?argv[0]:"";
        const auto separator=name.find_last_of("/\\");
        if(separator!=name.npos)name.remove_prefix(separator+1);
        battle_mask=(name=="srhd-v30-B3.nro" || name=="srhd-v30-B4.nro")?7:0;
        if(name=="srhd-v31-A.nro")battle_mask=7;
        if(name=="srhd-v34.nro"){
            battle_mask=895;
            if(auto* config=std::fopen((std::filesystem::path(log_root)/"gpu-v34-baseline.txt").c_str(),"r")){
                if(std::fgetc(config)=='1')battle_mask=383;
                std::fclose(config);
            }
        }
        if(name=="srhd-v33.nro"){
            battle_mask=383;
            if(auto* config=std::fopen("sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v30/gpu-v33-baseline.txt","r")){
                if(std::fgetc(config)=='1')battle_mask=127;
                std::fclose(config);
            }
        }
        if(name=="srhd-v32.nro"){
            battle_mask=255;
            if(auto* config=std::fopen("sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v30/gpu-v32-baseline.txt","r")){
                if(std::fgetc(config)=='1')battle_mask=127;
                std::fclose(config);
            }
        }
        if(name=="srhd-v31-B.nro"){
            battle_mask=127;
            if(auto* config=std::fopen("sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v30/gpu-experiments.txt","r")){
                const int flags=std::fgetc(config);
                std::fclose(config);
                if(flags>='0' && flags<='9')battle_mask=7+8*(flags-'0');
                if(flags>='a' && flags<='f')battle_mask=7+8*(flags-'a'+10);
            }
        }
        if(name!="srhd-v30-A3.nro" && battle_mask==0)
            std::fputs("[MATRIX_OPT] unrecognized filename; using control\n",stderr);
#endif
        std::fprintf(stderr,"[MATRIX_OPT] requested_battle_mask=%d heap_begin=%p heap_end=%p heap_override=%p heap_override_bytes=%llu\n",
            battle_mask,static_cast<void*>(fake_heap_start),static_cast<void*>(fake_heap_end),envGetHeapOverrideAddr(),
            static_cast<unsigned long long>(envGetHeapOverrideSize()));
#endif
        std::fprintf(stderr,"[E2E516_BUILD] version=%d logs=%s\n",MATRIXGAME_E2E516_VERSION,logs.c_str());
        mg::native_loop::SwitchBackend battle_backend(window,device,battle_mask);
        mg::native_loop::Scope battle_loop(battle_backend);
        bridge=&native;
        struct ResetBridge {~ResetBridge(){bridge=nullptr;}} reset_bridge;
        std::puts("E2E516 integrated TEST: ProgramMain starting");
        Rangers::ProgramMain();
        std::puts("E2E516 integrated TEST: ProgramMain returned");
        return 0;
    } catch(const std::exception& error){
        std::fprintf(stderr,"E2E516 integrated TEST stopped: %s\n",error.what());return 1;
    } catch(...){std::fprintf(stderr,"E2E516 integrated TEST stopped: non-standard exception\n");return 1;}
}
