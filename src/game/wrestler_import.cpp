#include "wrestler_import.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#endif

#include "custom_roster.h"
#include "json/json.hpp"

namespace {
    using wrestler_import::Entry;
    using wrestler_import::Roster;
    using Json = nlohmann::json;

    constexpr size_t rom_size = 32 * 1024 * 1024;
    constexpr std::array<uint8_t, 20> rom_sha1 = {
        0x44, 0x2D, 0x41, 0x7A, 0x52, 0xED, 0x67, 0x2C, 0xA1, 0xA4,
        0x7E, 0x72, 0x61, 0xA5, 0x41, 0x4D, 0xEB, 0xB1, 0xE2, 0x7A,
    }; // The same retail fingerprint as tools/verify-wm2000-rom.py.
    constexpr std::string_view batch_format = "vpw64deluxe-rom-profiles-1";
    constexpr std::streamoff max_profiles_size = 256 * 1024;

    uint16_t be16(std::span<const uint8_t> bytes, size_t offset) {
        return static_cast<uint16_t>((bytes[offset] << 8) | bytes[offset + 1]);
    }

    uint32_t be32(std::span<const uint8_t> bytes, size_t offset) {
        return (static_cast<uint32_t>(be16(bytes, offset)) << 16) | be16(bytes, offset + 2);
    }

    std::optional<std::string> displayed_name(std::span<const uint8_t> bytes) {
        const auto end = std::ranges::find(bytes, 0);
        if (end == bytes.end()) {
            return std::nullopt;
        }
        std::string name;
        bool short_only = false;
        for (auto it = bytes.begin(); it != end; ++it) {
            const auto c = *it;
            if (c == '{') {
                short_only = true;
            } else if (c == '}') {
                short_only = false;
            } else if (!short_only && c >= ' ' && c <= '~' && c != '<' && c != '>') {
                name.push_back(static_cast<char>(c));
            }
        }
        const auto first = name.find_first_not_of(' ');
        return first == name.npos ? std::string{} : name.substr(first, name.find_last_not_of(' ') - first + 1);
    }

    std::optional<Roster> parse_wm2000(std::span<const uint8_t> rom, std::string& error) {
        // The NTSC-U roster is a pointer table in the cartridge's initial load segment.
        // See the WM2K VPW Studio manual and Ultimate No Mercy's ri_wmroster format notes.
        constexpr size_t segment_rom = 0x1000;
        constexpr uint32_t segment_vram = 0x80000400;
        constexpr size_t segment_end = 0x144AA0;
        constexpr size_t pointer_table = 0x41DB0;
        constexpr size_t records = 76;
        constexpr size_t record_size = 36;
        constexpr size_t attire_size = 36;
        auto at = [&](uint32_t address, size_t count) -> std::span<const uint8_t> {
            const size_t offset = static_cast<uint32_t>(address - segment_vram) + segment_rom;
            if (address < segment_vram || offset > segment_end || count > segment_end - offset) {
                return {};
            }
            return rom.subspan(offset, count);
        };

        Roster roster{"wm2000", "ntsc-u-0", "WM2000", {}};
        std::set<uint16_t> ids;
        for (size_t index = 0; index < records; ++index) {
            const auto record = at(be32(rom, pointer_table + index * 4), record_size);
            if (record.empty()) {
                error = "The WM2000 roster points outside its data segment.";
                return std::nullopt;
            }
            const auto id = be16(record, 4);
            if (id == 0) {
                continue; // The first record is the empty selector entry.
            }
            auto name = displayed_name(at(be32(record, 0), 64));
            if (!name || name->empty() || !ids.insert(id).second) {
                error = "The WM2000 roster contains an invalid name or duplicate ID.";
                return std::nullopt;
            }
            const unsigned height = be16(record, 8);
            const unsigned weight = be16(record, 10);
            Entry entry{id, be16(record, 6), std::move(*name), {}, {}, be16(record, 12), be16(record, 14), 0};
            if (height <= 35) { // Inches above five feet. Later codes are descriptive sizes.
                entry.height_cm = ((60 + height) * 254 + 50) / 100;
            }
            if (weight < 500) { // The retail table uses 500 and 600 for unspecified weight.
                entry.weight_lb = 100 + weight;
            }
            for (size_t attire = 0; attire < 4; ++attire) {
                const auto pointer = be32(record, 20 + attire * 4);
                if (pointer == 0) {
                    continue;
                }
                if (at(pointer, attire_size).empty()) {
                    error = "A WM2000 attire reference points outside the roster data segment.";
                    return std::nullopt;
                }
                ++entry.attire_count;
            }
            roster.entries.push_back(std::move(entry));
        }
        return roster;
    }

    std::optional<uint16_t> parse_id(const Json& value) {
        if (!value.is_string()) {
            return std::nullopt;
        }
        const auto& text = value.get_ref<const std::string&>();
        uint16_t id = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
        if (text.size() != 4 || end != text.data() + text.size() || error != std::errc{} || id == 0) {
            return std::nullopt;
        }
        return id;
    }

    std::optional<unsigned> weight_in_kg(std::optional<unsigned> weight_lb) {
        if (!weight_lb) {
            return std::nullopt;
        }
        const auto kg = static_cast<unsigned>((*weight_lb * 45359237ull + 50000000ull) / 100000000ull);
        // A lighter weight is not representable in the Deluxe packed profile.
        return kg < 70 || kg > 325 ? std::nullopt : std::optional{kg};
    }
}

std::string wrestler_import::id_text(uint16_t id) {
    char formatted[5];
    std::snprintf(formatted, sizeof(formatted), "%04x", static_cast<unsigned>(id));
    return formatted;
}

std::optional<Roster> wrestler_import::read_rom(const std::filesystem::path& path, std::string& error) {
#ifdef _WIN32
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        error = "The source ROM could not be opened.";
        return std::nullopt;
    }
    if (input.tellg() != static_cast<std::streamoff>(rom_size)) {
        error = "Choose the 32 MiB WM2000 NTSC-U revision 0 ROM.";
        return std::nullopt;
    }
    std::vector<uint8_t> rom(rom_size);
    if (!input.seekg(0) || !input.read(reinterpret_cast<char*>(rom.data()), rom.size())) {
        error = "The source ROM could not be read.";
        return std::nullopt;
    }
    if (be32(rom, 0) != 0x80371240 || be32(rom, 0x3B) != 0x4E575845 || rom[0x3F] != 0) {
        error = "Choose the big-endian WM2000 NTSC-U revision 0 ROM (NWXE).";
        return std::nullopt;
    }
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0))) {
        error = "Windows could not open its SHA-1 provider.";
        return std::nullopt;
    }
    std::array<uint8_t, rom_sha1.size()> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, rom.data(), static_cast<ULONG>(rom.size()),
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!BCRYPT_SUCCESS(status) || digest != rom_sha1) {
        error = "The WM2000 ROM does not match the supported retail SHA-1.";
        return std::nullopt;
    }
    auto roster = parse_wm2000(rom, error);
    if (roster) {
        fprintf(stderr, "[import] WM2000 NTSC-U revision 0 verified; %zu source entries\n", roster->entries.size());
    }
    return roster;
#else
    (void)path;
    error = "Source ROM inspection is available in the Windows x64 build.";
    return std::nullopt;
#endif
}

std::optional<wrestler_import::Report> wrestler_import::import_profiles(const Roster& roster,
    std::span<const uint16_t> selected, const std::filesystem::path& path, std::string& error) {
    if (selected.empty()) {
        error = "Select at least one source wrestler.";
        return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > max_profiles_size) {
        error = "Choose a readable Deluxe profile or profile batch.";
        return std::nullopt;
    }
    std::string contents(static_cast<size_t>(size), '\0');
    if (!input.seekg(0) || !input.read(contents.data(), size)) {
        error = "The profile file could not be read.";
        return std::nullopt;
    }
    const auto json = Json::parse(contents, nullptr, false);
    if (!json.is_object() || !json.contains("format") || !json["format"].is_string()) {
        error = "The profile file needs a Deluxe manifest or a Deluxe profile batch.";
        return std::nullopt;
    }

    const std::string_view profile_format = json["format"].get_ref<const std::string&>();
    std::map<uint16_t, const Json*> profiles;
    if (profile_format == batch_format) {
        if (!json.contains("profiles") || !json["profiles"].is_array() || json["profiles"].size() > roster.entries.size()) {
            error = "The profile batch needs an array of source IDs and Deluxe profiles.";
            return std::nullopt;
        }
        for (const auto& item : json["profiles"]) {
            const auto id = item.is_object() && item.contains("source_id") ? parse_id(item["source_id"]) : std::nullopt;
            if (!id || !item.contains("profile") || !item["profile"].is_object() ||
                std::ranges::find(roster.entries, *id, &Entry::id) == roster.entries.end() ||
                !profiles.emplace(*id, &item["profile"]).second) {
                error = "The profile batch has a duplicate, invalid or unknown source ID.";
                return std::nullopt;
            }
        }
    } else if (selected.size() == 1 && (profile_format == "vpw64deluxe-caw-1" || profile_format == "vpw64deluxe-caw-2")) {
        profiles.emplace(selected.front(), &json);
    } else {
        error = "Choose one Deluxe manifest for one row, or a profile batch for multiple rows.";
        return std::nullopt;
    }

    Report report;
    for (const auto id : std::set(selected.begin(), selected.end())) {
        const auto source = std::ranges::find(roster.entries, id, &Entry::id);
        const auto mapped = profiles.find(id);
        if (source == roster.entries.end() || mapped == profiles.end()) {
            ++report.missing_profiles;
            continue;
        }
        const auto source_id = id_text(id);
        const auto destination = "caw-" + std::string(roster.game) + "-" + source_id;
        const auto weight_kg = weight_in_kg(source->weight_lb);
        const custom_roster::ImportProfile profile{destination, roster.category, roster.game, roster.revision,
            source_id, source->height_cm, weight_kg};
        std::string message;
        if (custom_roster::install(mapped->second->dump(), profile, message)) {
            ++report.ready;
        } else {
            ++report.rejected;
            if (report.first_issue.empty()) {
                report.first_issue = source_id + ": " + message;
            }
        }
        fprintf(stderr, "[import] %s %s: %s (source height %s, weight %s)\n",
            std::string(roster.game).c_str(), source_id.c_str(), message.c_str(),
            source->height_cm ? "available" : "unspecified", weight_kg ? "compatible" : "unavailable");
    }
    return report;
}
