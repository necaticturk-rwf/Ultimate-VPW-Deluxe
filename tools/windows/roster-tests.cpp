#include "custom_roster.h"
#include "roster_hooks.h"
#include "wrestler_import.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "json/json.hpp"
#include "librecomp/addresses.hpp"
#include "librecomp/game.hpp"
#include "ultramodern/error_handling.hpp"
#include "ultramodern/ultramodern.hpp"

namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;

    fs::path config_path;
    std::u8string save_subfolder;
    constexpr std::string_view original_save = "original save fixture";
    constexpr unsigned iron_kite_id = 0x0E01;
    constexpr unsigned imported_id = 0x0E02;

    void require(bool condition, const std::string& message) {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

    Json read_json(const fs::path& path) {
        std::ifstream file(path);
        return Json::parse(file);
    }

    bool install(const Json& manifest, std::string& message) {
        const auto source = config_path / "test-wrestler.json";
        std::ofstream file(source, std::ios::binary);
        file << manifest.dump();
        file.close();
        require(bool(file), "Could not write the roster test fixture.");
        return custom_roster::install(source, message);
    }

    void prepare() {
        std::string message;
        const auto result = custom_roster::prepare(message);
        require(result == custom_roster::Preparation::Ready, "Could not prepare the test profile. " + message);
        require(save_subfolder == u8"custom-rosters/registry", "Wrong save profile for a custom roster.");
    }

    gpr group_member(unsigned group, unsigned row, bool compact = false) {
        recomp_context ctx{};
        ctx.r4 = group;
        ctx.r5 = row;
        require(vpw64dx_roster_group_member(&ctx, compact), "Custom page was not handled.");
        return ctx.r2;
    }

    std::string group_label(uint8_t* rdram, unsigned group) {
        const auto label = vpw64dx_roster_group_address(S32(0x800A4510u + group * 0x38)) + 0x22;
        std::string text;
        for (unsigned index = 0; index < 22 && MEM_BU(index, label) != 0; ++index) {
            text.push_back(MEM_BU(index, label));
        }
        return text;
    }

    void check_layout(uint8_t* rdram, recomp_context& ctx) {
        vpw64dx_init_roster(rdram, &ctx);
        require(vpw64dx_roster_group_limit(rdram) == 20, "Incorrect category page count.");
        require(group_member(17, 0) == iron_kite_id && group_member(17, 1) == 0, "CUSTOM 1 changed.");
        require(group_member(18, 0) == imported_id && group_member(18, 7) == 0x0E09, "GUEST order changed.");
        require(group_member(19, 0) == 0x0E0A && group_member(19, 0, true) == 0x8C &&
            group_member(19, 1) == 0, "The second GUEST page did not resolve full and compact IDs.");
        require(group_label(rdram, 17) == "CUSTOM 1" && group_label(rdram, 18) == "GUEST" &&
            group_label(rdram, 19) == "GUEST 2", "The native group label did not match its page.");
        require(vpw64dx_roster_random_id(rdram, 100, 0) == 0x84, "Random did not include the named category.");
        require(!vpw64dx_roster_owns_id(0x0C01) && !vpw64dx_roster_owns_id(0x0D01),
            "The new ID range claims a native edit slot.");
    }

    void setup(const fs::path& iron_kite_path) {
        require(fs::create_directories(config_path / "saves"), "Expected a fresh roster test directory.");
        const auto standard_save = config_path / "saves/tanooki.vpw64deluxe.bin";
        std::ofstream(standard_save, std::ios::binary) << original_save;
        const auto profile = config_path / "wrestlers";
        const auto registry = profile / "registry.json";
        const auto iron_kite = read_json(iron_kite_path);
        std::string message;
        require(install(iron_kite, message), "The original Iron Kite manifest was rejected.");
        prepare();
        require(read_json(registry)["format"] == "vpw64deluxe-roster-1", "An existing roster changed format.");

        auto imported = iron_kite;
        imported["format"] = "vpw64deluxe-caw-2";
        imported["id"] = "caw-import-test";
        imported["name"] = "Original test profile";
        imported["category"] = "GUEST";
        imported["asset_source"] = "deluxe-rom";
        imported["source"] = {{"game", "original"}, {"revision", "1"}, {"wrestler_id", "first"}, {"conversion_version", 1}};
        auto invalid = imported;
        invalid["asset_source"] = "external";
        require(!install(invalid, message), "An unsupported asset source was accepted.");
        invalid = imported;
        invalid["moves"] = "01";
        require(!install(invalid, message), "An out-of-bounds moves record was accepted.");
        invalid = imported;
        invalid["source"]["conversion_version"] = -1;
        require(!install(invalid, message), "An invalid conversion version was accepted.");

        require(install(imported, message), "A named original profile could not be installed.");
        auto repeat = imported;
        repeat["id"] = "caw-import-alias";
        repeat["name"] = "Repeated import";
        repeat["source"]["conversion_version"] = 2;
        require(install(repeat, message) && !fs::exists(profile / "caw-import-alias"), "Repeated source created another slot.");
        invalid = imported;
        invalid["source"]["wrestler_id"] = "different";
        require(!install(invalid, message), "A different source took over an installed ID.");
        prepare();
        require(read_json(registry)["format"] == "vpw64deluxe-roster-2", "The registry did not preserve source metadata.");

        fs::rename(profile / "caw-import-test", config_path / "hidden");
        prepare();
        require(install(repeat, message) && !fs::exists(profile / "caw-import-alias") &&
            read_json(profile / "caw-import-test/wrestler.json")["name"] == "Original test profile",
            "Reinstalling a hidden source changed its ID or original profile.");
        for (unsigned index = 1; index <= 8; ++index) {
            const auto suffix = std::to_string(index);
            auto member = imported;
            member["id"] = "caw-page-test-" + suffix;
            member["source"]["wrestler_id"] = "page-" + suffix;
            require(install(member, message), "The second GUEST page could not be filled.");
        }
        prepare();
        std::vector<uint8_t> memory(8 * 1024 * 1024);
        auto* rdram = memory.data();
        recomp_context ctx{};
        check_layout(rdram, ctx);
        ctx.r4 = imported_id;
        require(vpw64dx_roster_lookup(&ctx, VPW_ROSTER_MOVES_ID4), "The named wrestler had no native edit record.");
        MEM_H(0, ctx.r2) = 43;
        require(vpw64dx_roster_save(rdram, &ctx), "The imported profile could not save an edit.");
        const auto slots = read_json(registry)["slots"];
        // The edited height follows the four 62-byte decoded attires.
        require(slots[1]["edit"].get<std::string>().substr(4 * 62 * 2, 4) == "002b", "The new height was not saved.");
        require(install(repeat, message) && read_json(registry)["slots"] == slots, "Reimport overwrote an edit.");
        const auto custom_save = config_path / "saves" / save_subfolder / standard_save.filename();
        for (const auto& path : {standard_save, custom_save}) {
            std::ifstream save(path, std::ios::binary);
            require(std::string(std::istreambuf_iterator<char>(save), {}) == original_save,
                "The standard save contents were not preserved when seeding the custom profile.");
        }

        config_path /= "page-capacity";
        fs::create_directory(config_path);
        for (unsigned index = 1; index <= 16; ++index) {
            const auto suffix = std::to_string(index);
            auto member = imported;
            member["id"] = "caw-limit-test-" + suffix;
            member["category"] = "LIMIT" + suffix;
            member["source"]["wrestler_id"] = "limit-" + suffix;
            require(install(member, message) == (index <= 15), "The engine's additional page limit was not enforced.");
        }
    }

    void restore() {
        const auto repeat = read_json(config_path / "test-wrestler.json");
        fs::rename(config_path / "wrestlers/caw-import-test", config_path / "hidden-after-edit");
        std::string message;
        require(install(repeat, message), "An edited wrestler could not be restored after restart.");
        prepare();
        std::vector<uint8_t> memory(8 * 1024 * 1024);
        auto* rdram = memory.data();
        recomp_context ctx{};
        check_layout(rdram, ctx);
        ctx.r4 = imported_id;
        require(vpw64dx_roster_lookup(&ctx, VPW_ROSTER_MOVES_ID4) && MEM_H(0, ctx.r2) == 43,
            "The same ID did not restore its edit after restart.");
    }

    void test_rom_import(const fs::path& iron_kite_path, const fs::path& source_rom) {
        using namespace wrestler_import;
        require(fs::create_directories(config_path), "Expected a fresh ROM import test directory.");
        std::string message;
        const auto actual = read_rom(source_rom, message);
        require(actual.has_value() && actual->entries.size() == 75, "The selected ROM did not return its 75 named entries. " + message);
        const auto actual_entry = std::ranges::find(actual->entries, 2, &Entry::id);
        require(actual_entry != actual->entries.end() && !actual_entry->name.empty() && actual_entry->compact_id == 2 &&
            actual_entry->height_cm == 196 && actual_entry->weight_lb == 275 && actual_entry->attire_count == 4,
            "The verified roster record did not resolve its dimensions and references.");

        const auto changed_rom = config_path / "changed.z64";
        fs::copy_file(source_rom, changed_rom);
        {
            std::fstream file(changed_rom, std::ios::binary | std::ios::in | std::ios::out);
            file.seekg(-1, std::ios::end);
            const auto last = file.get();
            file.seekp(-1, std::ios::end);
            file.put(static_cast<char>(last ^ 1));
            require(last != EOF && bool(file), "The checksum rejection fixture could not be written.");
        }
        require(!read_rom(changed_rom, message) && message.find("SHA-1") != std::string::npos, "A changed ROM passed identity verification.");
        fs::remove(changed_rom);

        // The importer uses synthetic source measurements and an original appearance and moves fixture.
        Roster roster{"wm2000", "ntsc-u-0", "WM2000", {
            {0x1234, 1, "Source row A", 183, 220, 0, 0, 0},
            {0x1235, 2, "Source row B", {}, 125, 0, 0, 0},
            {0x1236, 3, "Source row C", {}, {}, 0, 0, 0},
        }};
        const auto iron_kite = read_json(iron_kite_path);
        require(install(iron_kite, message), "The original fixture could not be installed.");
        const std::array<uint16_t, 1> individual{0x1234};
        const auto one = import_profiles(roster, individual, iron_kite_path, message);
        require(one && one->ready == 1 && one->rejected == 0, "The single-profile conversion failed. " + message);
        const auto library = config_path / "wrestlers";
        const auto first_profile = library / "caw-wm2000-1234/wrestler.json";
        const auto converted = read_json(first_profile);
        const auto& appearance = converted["appearance"].get_ref<const std::string&>();
        const auto fields = std::stoul(appearance.substr(0, 2), nullptr, 16) | (std::stoul(appearance.substr(2, 2), nullptr, 16) << 8);
        require((fields & 0x7F) == 33 && ((fields >> 7) & 0xFF) == 30, "Height or converted weight was packed incorrectly.");
        require(converted["category"] == "WM2000" && converted["source"]["wrestler_id"] == "1234" &&
            converted["name"] == iron_kite["name"] && converted["moves"] == iron_kite["moves"] &&
            appearance.substr(4, 418) == iron_kite["appearance"].get_ref<const std::string&>().substr(4, 418),
            "The import did not preserve the supplied design or stable source identity.");

        const auto batch_path = config_path / "original-profiles.json";
        auto batch = Json{{"format", "vpw64deluxe-rom-profiles-1"},
            {"profiles", Json::array({{{"source_id", "1234"}, {"profile", iron_kite}},
                {{"source_id", "1235"}, {"profile", iron_kite}}})}};
        std::ofstream(batch_path) << batch.dump();
        const std::array<uint16_t, 3> all{0x1234, 0x1235, 0x1236};
        const auto group = import_profiles(roster, all, batch_path, message);
        require(group && group->ready == 2 && group->missing_profiles == 1 && group->rejected == 0 &&
            read_json(first_profile) == converted, "Batch import miscounted, duplicated or changed the first import.");
        require(read_json(library / "caw-wm2000-1235/wrestler.json")["appearance"] == iron_kite["appearance"],
            "An unspecified or unrepresentable measurement replaced the supplied value.");
        batch["profiles"].push_back(batch["profiles"][0]);
        std::ofstream(batch_path) << batch.dump();
        require(!import_profiles(roster, all, batch_path, message), "A duplicate source mapping was accepted.");
        batch["profiles"][2] = {{"source_id", "1236"}, {"profile", iron_kite}};
        batch["profiles"][2]["profile"]["moves"] = "00";
        std::ofstream(batch_path) << batch.dump();
        const auto invalid = import_profiles(roster, all, batch_path, message);
        require(invalid && invalid->ready == 2 && invalid->rejected == 1 && !fs::exists(library / "caw-wm2000-1236"),
            "A damaged profile was registered as playable.");

        prepare();
        std::vector<uint8_t> memory(8 * 1024 * 1024);
        recomp_context ctx{};
        vpw64dx_init_roster(memory.data(), &ctx);
        require(group_label(memory.data(), 17) == "CUSTOM 1" && group_label(memory.data(), 18) == "WM2000" &&
            group_member(17, 0) == iron_kite_id && group_member(18, 0) == 0x0E02 && group_member(18, 1) == 0x0E03,
            "The converted profiles did not join the native roster with independent slots.");
    }
}

std::filesystem::path recomp::get_config_path() { return config_path; }
void* recomp::alloc(uint8_t* rdram, size_t size) { return size <= 0x400000 ? rdram + 0x400000 : nullptr; }
void ultramodern::set_initial_save_subfolder(std::u8string subfolder) { save_subfolder = std::move(subfolder); }
void ultramodern::error_handling::message_box(const char* msg) { throw std::runtime_error(msg); }

// The registry tests use a guest memory buffer and the runtime file operations.
// The packed-record decoders and save bit operations run in the gameplay smoke test.
extern "C" void func_80007238(uint8_t*, recomp_context*) {}
extern "C" void func_800F40F0(uint8_t*, recomp_context*) {}
extern "C" void func_80006F5C(uint8_t*, recomp_context*) {}
extern "C" void func_80007004(uint8_t*, recomp_context*) {}

int main(int argc, char** argv) {
    try {
        require(argc >= 3, "Use roster-tests <setup|restore|rom> <profile> [Iron Kite manifest] [WM2000 ROM].");
        config_path = argv[2];
        if (std::string_view(argv[1]) == "setup" && argc == 4) {
            setup(argv[3]);
        } else if (std::string_view(argv[1]) == "rom" && argc == 5) {
            test_rom_import(argv[3], argv[4]);
        } else {
            require(std::string_view(argv[1]) == "restore" && argc == 3, "Unknown roster test stage.");
            restore();
        }
        std::printf("Roster registry %s checks passed.\n", argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Roster regression failed: %s\n", error.what());
        return 1;
    }
}
