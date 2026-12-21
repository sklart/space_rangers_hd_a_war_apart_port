#include "user_root.hpp"
#include "controller_profile_storage.hpp"
#include "../../port/switch/app/storage_paths.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
namespace storage = srhd_awa::platform::user_root;
namespace app = srhd_awa::app;
namespace profiles = srhd_awa::platform::controller_profiles;
namespace profile_file = srhd_awa::platform::controller_profile_storage;

namespace {
std::string Bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

void CheckControllerProfile(const fs::path& root) {
    const auto primary = root / "config/controller.ini";
    const auto backup = root / "config/controller.ini.bak";
    storage::SetRoot(root.string(), storage::Layout::Product);
    constexpr auto legacy = "1 1 8000 715 0 1 1 0\r\n";
    std::ofstream(primary, std::ios::binary) << legacy;
    profile_file::Load();
    assert(profiles::Get().profile == profiles::Profile::Cursor);
    assert(profiles::Get().deadzone == 8000 && profiles::Get().pointer_speed == 715);
    assert(profiles::Get().invert_y && profiles::Get().acceleration);
    assert(Bytes(primary) == legacy);

    auto updated = profiles::Get();
    updated.pointer_speed = 900;
    assert(profile_file::Save(updated));
    assert(Bytes(backup) == legacy);
    const auto saved = Bytes(primary);
    assert(fs::create_directory(root / "config/controller.ini.tmp"));
    assert(!profile_file::Save(profiles::Settings{}));
    assert(Bytes(primary) == saved && Bytes(backup) == legacy);
    assert(fs::remove(root / "config/controller.ini.tmp"));

    const auto testing = root / "profiles/testing";
    storage::SetRoot(testing.string(), storage::Layout::Product);
    profile_file::Load();
    assert(profiles::Get().profile == profiles::Profile::Hybrid);
    assert(profiles::Get().pointer_speed == profiles::Settings{}.pointer_speed);
    assert(!fs::exists(testing / "config/controller.ini"));
    assert(profile_file::Save(profiles::Settings{}));
    const auto testing_contents = Bytes(testing / "config/controller.ini");

    std::ofstream(primary, std::ios::binary | std::ios::trunc) << "corrupt";
    storage::SetRoot(root.string(), storage::Layout::Product);
    profile_file::Load();
    assert(profiles::Get().profile == profiles::Profile::Cursor);
    assert(profiles::Get().pointer_speed == 715);
    assert(profile_file::Save(updated));
    assert(Bytes(primary) == saved && Bytes(backup) == legacy);
    assert(Bytes(testing / "config/controller.ini") == testing_contents);

    // Reproduce the SD-card failure: an empty destination and verified staging file.
    std::ofstream(primary, std::ios::binary | std::ios::trunc);
    std::ofstream(root / "config/controller.ini.tmp", std::ios::binary) << saved;
    storage::SetRoot(testing.string(), storage::Layout::Product);
    profile_file::Load();
    storage::SetRoot(root.string(), storage::Layout::Product);
    profile_file::Load();
    assert(profiles::Get().pointer_speed == updated.pointer_speed);
    assert(profile_file::Save(updated));
    assert(Bytes(primary) == saved && Bytes(backup) == legacy);
    assert(!fs::exists(root / "config/controller.ini.tmp"));
}
}

int main(int argc, char** argv) {
    const auto production = app::ProductStorage(app::DataProfile::Production);
    const auto testing = app::ProductStorage(app::DataProfile::Testing);
    const fs::path sd_root("sdmc:/switch/space-rangers-hd-a-war-apart");
    assert(production.game == sd_root / "game" && testing.game == production.game);
    assert(production.user == sd_root && testing.user == sd_root / "profiles/testing");
    assert(production.Logs() == sd_root / "logs");
    assert(testing.Logs() == sd_root / "profiles/testing/logs");
    assert(production.BattleOutputRoot().generic_wstring() == L"sdmc:/switch/space-rangers-hd-a-war-apart");
    assert(testing.BattleOutputRoot().generic_wstring() == L"sdmc:/switch/space-rangers-hd-a-war-apart/profiles/testing");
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
    const auto old_battle = root / "runtime/matrixgame/SpaceRangersHD";
    fs::create_directories(old_battle / "Cache");
    std::ofstream(old_battle / "Cache/map.cmap") << "cache";
    fs::create_directories(old_battle / "Screenshots");
    std::ofstream(old_battle / "Screenshots/battle.png") << "screenshot";
    std::ofstream(root / "config/########.log") << "old log";
    fs::create_directories(root / "config/Errors");
    std::ofstream(root / "config/Errors/error.log") << "error";
    assert(storage::NormalizeProductLayout());
    assert(fs::exists(root / "save/AutoSave.sav") && !fs::exists(root / "config/Save"));
    assert(fs::exists(root / "cache/matrixgame/map.cmap") && !fs::exists(old_battle));
    assert(!fs::exists(root / "runtime"));
    fs::create_directories(root / "runtime/migrations");
    std::ofstream(root / "runtime/migrations/receipt.json") << "receipt";
    assert(storage::NormalizeProductLayout());
    assert(fs::exists(root / "runtime/migrations/receipt.json"));
    fs::create_directory(root / "config/Save");
    assert(storage::NormalizeProductLayout() && !fs::exists(root / "config/Save"));
    assert(fs::exists(root / "screenshots/battle.png"));
    assert(fs::exists(root / "logs/legacy-session.log") && !fs::exists(root / "config/########.log"));
    assert(fs::exists(root / "logs/errors/error.log") && !fs::exists(root / "config/Errors"));
    assert(fs::path(storage::ResolveConfigPath("########.log")) == root / "logs/########.log");
    assert(fs::path(storage::ResolveConfigPath("Errors/new.log")) == root / "logs/errors/new.log");
    assert(fs::path(storage::ResolveConfigPath("Screenshots/new.png")) == root / "screenshots/new.png");
    assert(storage::NormalizeProductLayout()); // Retry after completed migration.
    fs::create_directory(root / "config/Save");
    std::ofstream(root / "config/Save/QuickSave.sav") << "conflicting";
    assert(!storage::NormalizeProductLayout());
    assert(fs::exists(root / "config/Save/QuickSave.sav"));
    std::ifstream existing(root / "save/QuickSave.sav");
    std::string contents; existing >> contents;
    assert(contents == "production");


    storage::SetRoot((root / "profiles/testing").string(), storage::Layout::Product);
    assert(storage::EnsureLayout());
    assert(fs::path(storage::ResolveConfigPath("save/QuickSave.sav")) ==
           root / "profiles/testing/save/QuickSave.sav");
    assert(!storage::ConfigFileExists(u"save/QuickSave.sav"));
    assert(storage::ResolveAbsoluteConfigPath(direct.c_str()).empty());
    CheckControllerProfile(root);
}
