#include "quicksave_transaction.hpp"
#include "user_root.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>

namespace fs = std::filesystem;
using namespace srhd_awa::platform::quicksave;

static void U32(std::vector<unsigned char>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>(value >> (i * 8)));
}
static void U16Text(std::vector<unsigned char>& out, const std::string& value) {
    for (const char byte : value) { out.push_back(static_cast<unsigned char>(byte)); out.push_back(0); }
    out.push_back(0); out.push_back(0);
}
static std::vector<unsigned char> ValidSave(const std::string& signature = "RSG",
                                            const std::string& version = "1.0") {
    std::vector<unsigned char> out;
    for (const auto& text : {signature, version, std::string("test"), std::string("1"),
                             std::string("100"), std::string("pilot"),
                             std::string("race"), std::string("EZ")})
        U16Text(out, text);
    U32(out, 0); U32(out, 0);
    const std::string state = "synthetic checked galaxy state for quicksave rotation";
    std::vector<unsigned char> compressed(compressBound(state.size()));
    uLongf size = compressed.size();
    assert(compress2(compressed.data(), &size,
                     reinterpret_cast<const Bytef*>(state.data()), state.size(), 1) == Z_OK);
    compressed.resize(size);
    U32(out, static_cast<std::uint32_t>(crc32(0,
        reinterpret_cast<const Bytef*>(compressed.data()), compressed.size())));
    constexpr std::int32_t seed = 1234567;
    U32(out, seed);
    U32(out, static_cast<std::uint32_t>(compressed.size()));
    std::int32_t rng = seed;
    for (auto byte : compressed) {
        const auto next = 16807 * (rng % 127773) - 2836 * (rng / 127773);
        rng = next <= 0 ? next + 0x7fffffff : next;
        out.push_back(byte ^ static_cast<unsigned char>(rng - 1));
    }
    return out;
}
static void Write(const fs::path& path, const std::vector<unsigned char>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    file.close(); assert(file.good());
}
static void Write(const fs::path& path, const std::string& text) {
    Write(path, std::vector<unsigned char>(text.begin(), text.end()));
}
static std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
static std::vector<fs::path> Slots(const fs::path& dir) {
    return {dir / "QuickSave.sav", dir / "QuickSave2.sav", dir / "QuickSave3.sav"};
}
static void Populate(const fs::path& dir) {
    fs::create_directories(dir);
    auto slots = Slots(dir);
    Write(slots[0], "old-1"); Write(slots[1], "old-2"); Write(slots[2], "old-3");
    Write(dir / "save.tmp", ValidSave());
    Write(dir / "QuickSave.sav.bak", "pre-existing-user-backup");
}
static void OriginalIntact(const fs::path& dir) {
    auto slots = Slots(dir);
    assert(Read(slots[0]) == "old-1");
    assert(Read(slots[1]) == "old-2");
    assert(Read(slots[2]) == "old-3");
    assert(Read(dir / "QuickSave.sav.bak") == "pre-existing-user-backup");
    assert(fs::is_regular_file(dir / "save.tmp"));
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path base(argv[1]);
    fs::create_directories(base);
    const auto root = base / ("run-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    const auto valid = ValidSave();
    {
        namespace storage = srhd_awa::platform::user_root;
        const auto product = fs::absolute(root / "product");
        storage::SetRoot(product.string(), storage::Layout::Product);
        assert(storage::EnsureLayout());
        const auto legacy_source = (product / "config/Save/save.tmp").u16string();
        const auto legacy_target = (product / "config/Save/QuickSave.sav").u16string();
        const auto source = product / "save/save.tmp";
        assert(CanCreateGameTemp(legacy_source.c_str()));
        Write(source, valid);
        const auto result = RotateGamePaths(legacy_source.c_str(), legacy_target.c_str(), 2);
        assert(result.ok && GameSavePathExists(legacy_target.c_str()));
        std::string detail;
        assert(ValidateSave(product / "save/QuickSave.sav", detail));
        assert(!fs::exists(product / "config/Save"));
        storage::SetRoot({});
    }
    {
        const auto dir = root / "typed-format";
        fs::create_directory(dir);
        std::string detail;
        Write(dir / "save.tmp", ValidSave("RSG64", "v168"));
        assert(ValidateSave(dir / "save.tmp", detail));
        Write(dir / "save.tmp", ValidSave("RSG64", "v167"));
        assert(!ValidateSave(dir / "save.tmp", detail));
        Write(dir / "save.tmp", ValidSave("RSG65", "v168"));
        assert(!ValidateSave(dir / "save.tmp", detail));
    }
    {
        const auto dir = root / "success"; Populate(dir);
        std::string detail;
        assert(ValidateSave(dir / "save.tmp", detail));
        auto result = Rotate(dir / "save.tmp", Slots(dir));
        if (!result.ok) std::fprintf(stderr, "rotate failure: %s\n", result.detail.c_str());
        assert(result.ok);
        assert(Read(Slots(dir)[1]) == "old-1");
        assert(Read(Slots(dir)[2]) == "old-2");
        assert(Read(dir / "QuickSave.sav.bak") == "pre-existing-user-backup");
        assert(Read(result.backup_directory / "slot3.orig") == "old-3");
        assert(Read(result.backup_directory / "slot1.orig") == "old-1");
        assert(Read(Slots(dir)[0]) == std::string(valid.begin(), valid.end()));
        assert(fs::is_regular_file(dir / "save.tmp"));
        assert(Recover(dir).ok);
        // All backup slots are reserved. A new save must fail before touching slots.
        for (unsigned i = 2; i <= 16; ++i) {
            char name[32]; std::snprintf(name, sizeof(name), "txn-%02u", i);
            fs::create_directory(dir / ".e2e4-quicksave-backups" / name);
            fs::copy_file(result.backup_directory / "manifest",
                          dir / ".e2e4-quicksave-backups" / name / "manifest");
            Write(dir / ".e2e4-quicksave-backups" / name / "committed", "complete\n");
        }
        result = Rotate(dir / "save.tmp", Slots(dir));
        assert(!result.ok && result.detail.find("limit") != std::string::npos);
        assert(Read(Slots(dir)[1]) == "old-1");
    }
    {
        const auto dir = root / "invalid"; Populate(dir);
        auto bytes = valid;
        bytes.back() ^= 1;
        Write(dir / "save.tmp", bytes);
        assert(!Rotate(dir / "save.tmp", Slots(dir)).ok);
        OriginalIntact(dir);
        Write(dir / "save.tmp", std::vector<unsigned char>(valid.begin(), valid.end() - 1));
        assert(!Rotate(dir / "save.tmp", Slots(dir)).ok);
        OriginalIntact(dir);
    }
    {
        const auto dir = root / "sparse";
        fs::create_directories(dir);
        Write(Slots(dir)[0], "single-old-slot");
        Write(dir / "save.tmp", valid);
        const auto result = Rotate(dir / "save.tmp", Slots(dir));
        assert(result.ok);
        assert(Read(Slots(dir)[1]) == "single-old-slot");
        assert(!fs::exists(Slots(dir)[2]));
        assert(Read(result.backup_directory / "slot1.orig") == "single-old-slot");
        assert(!fs::exists(result.backup_directory / "slot2.orig"));
    }
    // Count the live operation hooks so a new stage cannot silently escape
    // the exhaustive failure and crash loops below.
    int operation_count = 0;
    {
        const auto dir = root / "count-operations"; Populate(dir);
        assert(Rotate(dir / "save.tmp", Slots(dir), [&](const char*) {
            ++operation_count; return true;
        }).ok);
    }
    assert(operation_count > 20);
    for (const char* failed_read : {"read-new-save", "read-original-slot"}) {
        const auto dir = root / failed_read; Populate(dir);
        const auto result = Rotate(dir / "save.tmp", Slots(dir), [failed_read](const char* step) {
            return std::string(step) != failed_read;
        });
        assert(!result.ok);
        OriginalIntact(dir);
    }
    // Fail every read and mutating stage. Successful rollback retains backup.
    for (int fail_at = 1; fail_at <= operation_count; ++fail_at) {
        const auto dir = root / ("fault-" + std::to_string(fail_at)); Populate(dir);
        int call = 0;
        const Fault fail = [&](const char*) { return ++call != fail_at; };
        const auto result = Rotate(dir / "save.tmp", Slots(dir), fail);
        assert(!result.ok);
        OriginalIntact(dir);
        const auto recovery = Recover(dir);
        assert(recovery.ok || recovery.detail.find("manifest") != std::string::npos);
    }
    // A process can stop without running the in-process rollback. Recovery
    // must reconstruct every original slot from the on-disk manifest.
    for (int stop_at = 1; stop_at <= operation_count; ++stop_at) {
        const auto dir = root / ("crash-" + std::to_string(stop_at)); Populate(dir);
        int call = 0;
        try {
            Rotate(dir / "save.tmp", Slots(dir), [&](const char*) {
                if (++call == stop_at) throw std::runtime_error("simulated power interruption");
                return true;
            });
            assert(false);
        } catch (const std::runtime_error&) {}
        auto recovered = Recover(dir);
        if (fs::exists(dir / ".e2e4-quicksave-backups" / "txn-01" / "manifest"))
            assert(recovered.ok && recovered.recovered);
        OriginalIntact(dir);
    }
    {
        const auto dir = root / "late-collision"; Populate(dir);
        bool inserted = false;
        const auto result = Rotate(dir / "save.tmp", Slots(dir), [&](const char* step) {
            if (!inserted && std::string(step) == "publish-copy") {
                Write(Slots(dir)[0], "late-user-file");
                inserted = true;
            }
            return true;
        });
        assert(inserted && !result.ok);
        OriginalIntact(dir);
        assert(Read(result.backup_directory / "slot1.interrupted") == "late-user-file");
    }
    {
        // A persistent write failure may also prevent automatic rollback.
        // Recovery must retain snapshots and succeed once space is available.
        const auto dir = root / "no-space"; Populate(dir);
        const auto result = Rotate(dir / "save.tmp", Slots(dir), [](const char* step) {
            const std::string operation(step);
            return operation != "publish-copy" && operation != "restore-copy";
        });
        assert(!result.ok && result.detail.find("rollback FAILED") != std::string::npos);
        assert(Read(result.backup_directory / "slot1.orig") == "old-1");
        assert(fs::is_regular_file(dir / "save.tmp"));
        assert(Recover(dir).ok);
        OriginalIntact(dir);
    }
    {
        const auto dir = root / "symlink"; Populate(dir);
        std::error_code ec;
        fs::remove(Slots(dir)[1]);
        fs::create_symlink(Slots(dir)[0], Slots(dir)[1], ec);
        if (!ec) {
            assert(!Rotate(dir / "save.tmp", Slots(dir)).ok);
            assert(Read(Slots(dir)[0]) == "old-1");
        }
    }
    {
        const auto dir = root / "recovery"; Populate(dir);
        auto result = Rotate(dir / "save.tmp", Slots(dir)); assert(result.ok);
        fs::remove(result.backup_directory / "committed");
        auto failed = Recover(dir, [](const char* step) {
            return std::string(step) != "quarantine-remove";
        });
        assert(!failed.ok);
        assert(Read(result.backup_directory / "slot1.orig") == "old-1");
        assert(fs::is_regular_file(dir / "save.tmp"));
        auto recovered = Recover(dir); assert(recovered.ok && recovered.recovered);
        OriginalIntact(dir);
        assert(Read(result.backup_directory / "slot1.interrupted") ==
               std::string(valid.begin(), valid.end()));
    }
    {
        const auto dir = root / "partial-restore"; Populate(dir);
        const auto transaction = Rotate(dir / "save.tmp", Slots(dir));
        assert(transaction.ok);
        fs::remove(transaction.backup_directory / "committed");
        try {
            Recover(dir, [&](const char* step) {
                if (std::string(step) == "restore-copy") {
                    Write(Slots(dir)[0], "partial-restore-write");
                    throw std::runtime_error("interrupted restoration write");
                }
                return true;
            });
            assert(false);
        } catch (const std::runtime_error&) {}
        const auto recovered = Recover(dir);
        assert(recovered.ok && recovered.recovered);
        OriginalIntact(dir);
        assert(Read(transaction.backup_directory / "slot1.interrupted.1") ==
               "partial-restore-write");
    }
    {
        const auto dir = root / "manual-save";
        fs::create_directory(dir);
        const auto source = dir / "save.tmp";
        const auto target = dir / "Manual1.sav";
        const auto temp_name = source.u16string();
        const auto target_name = target.u16string();
        Write(target, ValidSave("RSG64", "v168"));
        const auto previous = Read(target);
        Write(source, "damaged");
        assert(!ReplaceGameSavePath(temp_name.c_str(), target_name.c_str()).ok);
        assert(Read(target) == previous && Read(source) == "damaged");
        Write(source, ValidSave("RSG64", "v168"));
        assert(ReplaceGameSavePath(temp_name.c_str(), target_name.c_str()).ok);
        assert(GameSavePathExists(target_name.c_str()));
        assert(Read(target) == previous && Read(target.string() + ".bak") == previous);
        assert(!fs::exists(source));
        Write(source, ValidSave("RSG64", "v168"));
        assert(ReplaceGameSavePath(temp_name.c_str(), target_name.c_str()).ok);
        assert(fs::exists(target.string() + ".bak.1"));
        std::error_code error;
        fs::remove(target, error);
        fs::create_symlink(target.string() + ".bak", target, error);
        if (!error) {
            Write(source, ValidSave("RSG64", "v168"));
            assert(!ReplaceGameSavePath(temp_name.c_str(), target_name.c_str()).ok);
            assert(fs::exists(source));
        }
        const auto unicode_target = dir / fs::path(u"Ручной.sav");
        const auto unicode_name = unicode_target.u16string();
        Write(source, ValidSave("RSG64", "v168"));
        assert(ReplaceGameSavePath(temp_name.c_str(), unicode_name.c_str()).ok);
        assert(GameSavePathExists(unicode_name.c_str()));
        assert(!GameSavePathExists(u"Несуществующий.sav"));
        const auto original_unicode = Read(unicode_target);
        Write(source, ValidSave("RSG64", "v168"));
        bool publishing = false;
        const auto failed = ReplaceGameSavePath(temp_name.c_str(), unicode_name.c_str(),
            [&](const char* operation) {
                if (std::string(operation) == "manual-publish") publishing = true;
                return !(publishing && std::string(operation) == "copy-before-flush");
            });
        assert(!failed.ok && Read(unicode_target) == original_unicode);
        assert(fs::exists(source));
        const auto retained = Read(source);
        auto prepared = PrepareGameTemp(temp_name.c_str());
        assert(prepared.ok && prepared.recovered && !fs::exists(source));
        assert(prepared.backup_directory.extension() == ".sav");
        assert(Read(prepared.backup_directory) == retained);
        // A malformed partial write is retained too; it must not poison all
        // subsequent attempts or be silently discarded.
        Write(source, "incomplete previous serialization");
        prepared = PrepareGameTemp(temp_name.c_str());
        assert(prepared.ok && Read(prepared.backup_directory) == "incomplete previous serialization");
        assert(prepared.backup_directory.extension() == ".tmp");
        assert(CanCreateGameTemp(temp_name.c_str()));
        Write(source, ValidSave("RSG64", "v168"));
        assert(ReplaceGameSavePath(temp_name.c_str(), unicode_name.c_str()).ok);
    }
    {
        const auto dir = root / "manual-process-interruption";
        fs::create_directories(dir);
        const auto source = dir / "save.tmp", target = dir / fs::path(u"Ручной Ёж.sav");
        Write(target, ValidSave("RSG", "v167")); Write(source, ValidSave("RSG64", "v168"));
        const auto old_bytes = Read(target), next = Read(source);
        try {
            ReplaceGameSavePath(source.u16string().c_str(), target.u16string().c_str(), [](const char* operation) {
                if (std::string(operation) == "manual-publish") throw std::runtime_error("process stopped");
                return true;
            });
            assert(false);
        } catch (const std::runtime_error&) {}
        assert(!fs::exists(target));
        const auto recovered = Recover(dir);
        assert(recovered.ok && recovered.recovered && Read(target) == old_bytes && Read(source) == next);
        assert(Recover(dir).ok && Read(target) == old_bytes);
        assert(ReplaceGameSavePath(source.u16string().c_str(), target.u16string().c_str()).ok);
        assert(Read(target) == next && Read(target.string() + ".bak") == old_bytes);
    }
}
