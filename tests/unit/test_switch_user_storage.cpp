#include "user_root.hpp"
#include "../../port/switch/app/storage_paths.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
namespace storage = srhd_awa::platform::user_root;
namespace app = srhd_awa::app;

int main(int argc, char** argv) {
    const auto production = app::ProductStorage(app::DataProfile::Production);
    const auto testing = app::ProductStorage(app::DataProfile::Testing);
    const fs::path sd_root("sdmc:/switch/space-rangers-hd-a-war-apart");
    assert(production.game == sd_root / "game" && testing.game == production.game);
    assert(production.user == sd_root && testing.user == sd_root / "profiles/testing");
    assert(production.Logs() == sd_root / "logs");
    assert(testing.Logs() == sd_root / "profiles/testing/logs");
    assert(production.BattleRuntime().generic_wstring() == L"sdmc:/switch/space-rangers-hd-a-war-apart/runtime/matrixgame");
    assert(testing.BattleRuntime().generic_wstring() == L"sdmc:/switch/space-rangers-hd-a-war-apart/profiles/testing/runtime/matrixgame");
    assert(argc == 2);
    const auto parent = fs::absolute(argv[1]);
    fs::create_directories(parent);
    const auto root = parent / ("storage-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    storage::SetRoot(root.string());
    assert(storage::EnsureLayout());
    fs::create_directory(root / "config/Save");
    std::ofstream(root / "config/Save/AutoSave.sav") << "legacy";
    const fs::path legacy_save = storage::ResolveConfigPath("save/autosave.sav");
    assert(legacy_save.parent_path() == root / "config/Save");
    assert(fs::equivalent(legacy_save, root / "config/Save/AutoSave.sav"));

    storage::SetRoot(root.string(), storage::Layout::Product);
    assert(storage::EnsureLayout() && fs::is_directory(root / "cache"));
    std::ofstream(root / "save/QuickSave.sav") << "production";
    assert(fs::path(storage::ResolveConfigPath("Save/QuickSave.sav")) == root / "save/QuickSave.sav");
    const auto save = (root / "config/Save/QuickSave.sav").u16string();
    assert(fs::path(storage::ResolveAbsoluteConfigPath(save.c_str())) == root / "save/QuickSave.sav");
    const auto direct = (root / "save/QuickSave.sav").u16string();
    assert(fs::path(storage::ResolveAbsoluteConfigPath(direct.c_str())) == root / "save/QuickSave.sav");
    assert(storage::ResolveConfigPath("sdmc:/another-folder/QuickSave.sav").empty());
    assert(storage::ResolveConfigPath("../game/game.pkg").empty());
    assert(!fs::exists(root / "save/AutoSave.sav"));
    assert(fs::exists(root / "config/Save/AutoSave.sav"));

    storage::SetRoot((root / "profiles/testing").string(), storage::Layout::Product);
    assert(storage::EnsureLayout());
    assert(fs::path(storage::ResolveConfigPath("save/QuickSave.sav")) ==
           root / "profiles/testing/save/QuickSave.sav");
    assert(!storage::ConfigFileExists(u"save/QuickSave.sav"));
    assert(storage::ResolveAbsoluteConfigPath(direct.c_str()).empty());
}
