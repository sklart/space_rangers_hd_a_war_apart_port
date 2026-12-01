// SPDX-License-Identifier: GPL-2.0-or-later
// Experimental full E2E516 startup with the existing shared native presenter.
// This is not the completed SDL/deko handoff; see the integration report.
#include "../../switch/app/original_game.hpp"
#include "legacy_battle_profiles.hpp"
#include "switch_services.hpp"
#include "ec_file_adapter.hpp"
#include "user_root.hpp"
#include "e2e515_perf.hpp"
#include <switch.h>
#include <cstdio>
#include <filesystem>
#include <optional>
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

int main([[maybe_unused]] int argc,[[maybe_unused]] char** argv){
    try {
        srhd_awa::app::InitializeSwitchServices();
        // A fresh isolated profile preserves any empty CFG.TXT left by the
        // previous std::filesystem::copy_file failure, without replacing it.
        const auto root=std::filesystem::path(srhd_awa::app::SwitchRoot);
        const srhd_awa::app::StoragePaths paths{root/"game",root/"integrated-e2e516-test-v30"};
        constexpr auto log_root="sdmc:/switch/space-rangers-hd-a-war-apart/integrated-e2e516-test-v"
            SRHD_STRING(MATRIXGAME_E2E516_VERSION);
        platform::ec_file::SetUserRoot(paths.user.generic_string());
        platform::ec_file::SetGameRoot(paths.game.generic_string());
        if(!platform::user_root::EnsureLayout())throw std::runtime_error("user data layout unavailable");
        const auto logs=std::filesystem::path(log_root)/"logs";
        std::error_code error;
        std::filesystem::create_directories(logs,error);
        if(error || !std::freopen((logs/"stdout.log").c_str(),"a",stdout) ||
           !std::freopen((logs/"stderr.log").c_str(),"a",stderr))
            throw std::runtime_error("isolated log files unavailable");
        std::setvbuf(stdout,nullptr,_IONBF,0);std::setvbuf(stderr,nullptr,_IONBF,0);
        std::filesystem::current_path(paths.game,error);
        if(error)throw std::runtime_error("game directory unavailable");
#ifndef MATRIXGAME_FIXED_PRESET_NO_PERF_WRITER
        platform::perf515::SetDefaultMode(2);
        platform::perf515::Session performance(log_root);
#else
        // The fixed A/B pair uses the direct MATRIX_GPU and UI_PERF logs.
        // Atmosphere's v30-B crash report pointed to the background SD writer.
        std::fputs("E2E516 fixed preset: background perf writer disabled\n", stderr);
#endif
        std::optional<p::OptimizationBits> battle_mask;
#ifdef MATRIXGAME_INTEGRATED_BATTLE_AB
#if MATRIXGAME_E2E516_VERSION >= 35
        constexpr int version=MATRIXGAME_E2E516_VERSION;
        battle_mask=version>=63?p::BattleV63Mask:version==62?p::BattleV62Mask:version==61?p::BattleV61Mask:version>=58?p::BattleV58Mask:version==57?p::BattleV57Mask:version==56?p::BattleV56Mask:version==55?p::BattleV55Mask:version==54?p::BattleV54Mask:version==53?p::BattleV53Mask:version>=51?p::BattleV51Mask:version==50?p::BattleV50Mask:version==49?p::BattleV49Mask:version==48?p::BattleV48Mask:version>=46?p::BattleV47Mask:version==45?134217599u:version==44?67108735u:version==43?33554303u:version==42?p::BattleV42Mask:version==41?8388479u:version==40?4194175u:version==39?2097023u:version==38?524159u:version==37?130943u:version==36?32639u:3967u;
        if(auto* config=std::fopen((std::filesystem::path(log_root)/"gpu-baseline.txt").c_str(),"r")){
            if(std::fgetc(config)=='1')battle_mask=version>=63?p::BattleV62Mask:version==62?p::BattleV61Mask:version==61?p::BattleV58Mask:version>=58?p::BattleV57Mask:version==57?p::BattleV56Mask:version==56?p::BattleV55Mask:version==55?p::BattleV54Mask:version==54?p::BattleV53Mask:version==53?p::BattleV51Mask:version>=51?p::BattleV50Mask:version==50?p::BattleV49Mask:version==49?p::BattleV48Mask:version==48?p::BattleV47Mask:version==47?p::BattleV42Mask:version==46?134217599u:version==45?67108735u:version==44?33554303u:version==43?p::BattleV42Mask:version==42?8388479u:version==41?4194175u:version==40?2097023u:version==39?524159u:version==38?130943u:version==37?32639u:version==36?3967u:895u;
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
        std::fprintf(stderr,"[MATRIX_OPT] requested_battle_mask=%llu heap_begin=%p heap_end=%p heap_override=%p heap_override_bytes=%llu\n",
            static_cast<unsigned long long>(*battle_mask),static_cast<void*>(fake_heap_start),static_cast<void*>(fake_heap_end),envGetHeapOverrideAddr(),
            static_cast<unsigned long long>(envGetHeapOverrideSize()));
#endif
        std::fprintf(stderr,"[E2E516_BUILD] version=%d logs=%s\n",MATRIXGAME_E2E516_VERSION,logs.c_str());
        srhd_awa::app::RunOriginalGame(paths,battle_mask);
        return 0;
    } catch(const std::exception& error){
        std::fprintf(stderr,"E2E516 integrated TEST stopped: %s\n",error.what());return 1;
    } catch(...){std::fprintf(stderr,"E2E516 integrated TEST stopped: non-standard exception\n");return 1;}
}
