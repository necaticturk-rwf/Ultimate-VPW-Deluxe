#include "custom_roster.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include "json/json.hpp"
#include "librecomp/game.hpp"
#include "ultramodern/ultramodern.hpp"

namespace {
    constexpr std::string_view format = "vpw64deluxe-caw-1";
    constexpr size_t max_wrestlers = 16;
    constexpr size_t appearance_size = 0xD7;
    constexpr size_t moves_size = 0xB8;
    constexpr size_t first_edit_appearance = 98 * appearance_size;
    constexpr size_t first_edit_moves = 0x5FBE;
    constexpr size_t wrestler_bank_size = 0x6B42;
    constexpr uint32_t wrestler_bank_pointer = 0x80108CC0;
    constexpr uint32_t rdram_size = 8 * 1024 * 1024;
    constexpr std::streamoff max_manifest_size = 8192;
    static_assert(first_edit_moves + max_wrestlers * moves_size == wrestler_bank_size - 4);

    struct Wrestler {
        std::string id;
        std::string name;
        std::array<uint8_t, appearance_size> appearance;
        std::array<uint8_t, moves_size> moves;
    };

    // The launcher publishes this snapshot before start_game wakes the game thread.
    // All following access is from the game's save loader.
    std::vector<Wrestler> active_wrestlers;
    bool activated = false;

    std::filesystem::path library_path() {
        return recomp::get_config_path() / "wrestlers";
    }

    uint32_t checksum(std::span<const uint8_t> data) {
        uint32_t sum = 0;
        for (size_t i = 0; i < data.size(); ++i) {
            sum += (static_cast<uint32_t>(data[i]) << (i % 16)) + static_cast<uint32_t>(i);
        }
        return sum;
    }

    bool verified_record(std::span<const uint8_t> record) {
        uint32_t expected = 0;
        for (const auto byte : record.last(4)) {
            expected = (expected << 8) | byte;
        }
        return checksum(record.first(record.size() - 4)) == expected;
    }

    bool decode_hex(std::string_view text, std::span<uint8_t> bytes) {
        if (text.size() != bytes.size() * 2) {
            return false;
        }
        for (auto& byte : bytes) {
            const auto* begin = text.data();
            const auto [end, error] = std::from_chars(begin, begin + 2, byte, 16);
            if (error != std::errc{} || end != begin + 2) {
                return false;
            }
            text.remove_prefix(2);
        }
        return true;
    }

    bool valid_id(std::string_view id) {
        // Avoid names Windows reserves for devices, even on a different development OS.
        return id.starts_with("caw-") && id.size() > 4 && id.size() <= 48 &&
            std::ranges::all_of(id, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
            });
    }

    bool read_manifest(const std::filesystem::path& path, Wrestler& out, std::string& contents, std::string& error) {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = input.tellg();
        if (size <= 0 || size > max_manifest_size) {
            error = "Choose a readable Deluxe custom wrestler manifest.";
            return false;
        }
        contents.resize(static_cast<size_t>(size));
        if (!input.seekg(0) || !input.read(contents.data(), size)) {
            error = "The wrestler manifest could not be read.";
            return false;
        }
        const auto json = nlohmann::json::parse(contents, nullptr, false);
        const auto has_text = [&](const char* key) {
            return json.contains(key) && json[key].is_string();
        };
        if (!json.is_object() || !has_text("format") || json["format"].get<std::string>() != format ||
            !has_text("id") || !has_text("name") || !has_text("appearance") || !has_text("moves")) {
            error = "This file is not a Deluxe custom wrestler manifest.";
            return false;
        }

        out.id = json["id"].get<std::string>();
        out.name = json["name"].get<std::string>();
        if (!valid_id(out.id) || out.name.empty() || out.name.size() > 72 ||
            std::ranges::any_of(out.name, [](unsigned char c) { return c < ' ' || c == 127; })) {
            error = "The wrestler needs a valid caw- ID and a display name.";
            return false;
        }
        if (!decode_hex(json["appearance"].get_ref<const std::string&>(), out.appearance) ||
            !decode_hex(json["moves"].get_ref<const std::string&>(), out.moves) ||
            !verified_record(out.appearance) || !verified_record(out.moves)) {
            error = "The native appearance or moves record is damaged or incompatible.";
            return false;
        }
        return true;
    }

    void log_rejected(const std::filesystem::path& path, const std::string& error) {
        const auto name = path.u8string();
        fprintf(stderr, "[roster] %s: %s\n", reinterpret_cast<const char*>(name.c_str()), error.c_str());
    }

    bool read_library(std::vector<Wrestler>& wrestlers, std::string& error) {
        std::error_code ec;
        const auto root = library_path();
        if (!std::filesystem::exists(root, ec) && !ec) {
            return true;
        }
        for (auto it = std::filesystem::directory_iterator(root, ec);
             !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (!std::filesystem::is_directory(it->symlink_status(ec))) {
                continue;
            }
            const auto manifest = it->path() / "wrestler.json";
            if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(manifest, ec))) {
                if (ec == std::errc::no_such_file_or_directory) {
                    ec.clear();
                }
                continue;
            }
            Wrestler wrestler;
            std::string contents;
            std::string issue;
            if (!read_manifest(manifest, wrestler, contents, issue)) {
                log_rejected(manifest, issue);
                continue;
            }
            if (it->path().filename() != wrestler.id) {
                log_rejected(manifest, "The folder name must match the wrestler ID.");
                continue;
            }
            wrestlers.push_back(std::move(wrestler));
        }
        if (ec) {
            error = "The custom wrestler folder could not be read.";
            log_rejected(root, ec.message());
            return false;
        }
        if (wrestlers.size() > max_wrestlers) {
            error = "The custom roster holds up to 16 wrestlers. Move a wrestler folder out of the library to make room.";
            return false;
        }
        std::ranges::sort(wrestlers, {}, &Wrestler::id);
        return true;
    }

    std::u8string save_subfolder(std::span<const Wrestler> wrestlers) {
        // A different ID list changes the slot assignments, so it gets its own save.
        uint64_t hash = 14695981039346656037ull;
        for (const auto& wrestler : wrestlers) {
            for (const unsigned char c : wrestler.id) {
                hash = (hash ^ c) * 1099511628211ull;
            }
            hash *= 1099511628211ull; // A zero byte separates IDs.
        }
        std::array<char, 17> hex{};
        std::to_chars(hex.data(), hex.data() + hex.size() - 1, hash, 16);
        return u8"rosters/" + std::u8string(reinterpret_cast<const char8_t*>(hex.data()));
    }
}

bool custom_roster::install(const std::filesystem::path& manifest, std::string& message) {
    Wrestler wrestler;
    std::string contents;
    if (!read_manifest(manifest, wrestler, contents, message)) {
        log_rejected(manifest, message);
        return false;
    }
    std::vector<Wrestler> current;
    if (!read_library(current, message)) {
        return false;
    }
    if (current.size() == max_wrestlers) {
        message = "All 16 custom roster slots are in use.";
        return false;
    }

    const auto folder = library_path() / wrestler.id;
    std::error_code ec;
    std::filesystem::create_directories(folder.parent_path(), ec);
    if (ec || !std::filesystem::create_directory(folder, ec)) {
        message = ec ? "The wrestler folder could not be created." : "A wrestler with this ID already has a folder.";
        return false;
    }

    const auto pending = folder / "wrestler.tmp";
    std::ofstream output(pending, std::ios::binary);
    output.write(contents.data(), contents.size());
    output.close();
    if (output) {
        std::filesystem::rename(pending, folder / "wrestler.json", ec);
    }
    if (!output || ec) {
        std::filesystem::remove(pending, ec);
        std::filesystem::remove(folder, ec);
        message = "The wrestler could not be saved in the custom roster folder.";
        return false;
    }
    message = wrestler.name + " is ready in the custom roster. Choose Play Custom Roster to use the Edit groups.";
    fprintf(stderr, "[roster] installed %s\n", wrestler.id.c_str());
    return true;
}

bool custom_roster::prepare(std::string& message) {
    std::vector<Wrestler> wrestlers;
    if (!read_library(wrestlers, message)) {
        return false;
    }
    if (wrestlers.empty()) {
        message = "Import a Deluxe custom wrestler manifest to start a custom roster. See debug.log for rejected files.";
        return false;
    }
    auto subfolder = save_subfolder(wrestlers);
    const auto profile_path = recomp::get_config_path() / "saves" / subfolder;
    std::error_code ec;
    std::filesystem::create_directories(profile_path, ec);
    if (ec) {
        log_rejected(profile_path, ec.message());
        message = "The separate custom roster save folder could not be created.";
        return false;
    }
    ultramodern::set_initial_save_subfolder(std::move(subfolder));
    active_wrestlers = std::move(wrestlers);
    return true;
}

// Called before the original game unpacks the verified SRAM wrestler bank.
extern "C" void vpw64dx_apply_custom_roster(uint8_t* rdram) {
    if (active_wrestlers.empty() || activated) {
        return;
    }
    const uint32_t guest_bank = MEM_W(0, static_cast<int32_t>(wrestler_bank_pointer));
    const uint32_t bank = guest_bank - 0x80000000u;
    if (bank > rdram_size - wrestler_bank_size) {
        fprintf(stderr, "[roster] no valid guest wrestler bank available\n");
        return;
    }
    std::array<uint8_t, wrestler_bank_size> data;
    for (size_t i = 0; i < data.size(); ++i) {
        data[i] = rdram[(bank + i) ^ 3];
    }
    if (!verified_record(data)) {
        fprintf(stderr, "[roster] guest wrestler bank checksum did not match\n");
        return;
    }

    for (size_t slot = 0; slot < active_wrestlers.size(); ++slot) {
        const auto& wrestler = active_wrestlers[slot];
        std::ranges::copy(wrestler.appearance, data.begin() + first_edit_appearance + slot * appearance_size);
        std::ranges::copy(wrestler.moves, data.begin() + first_edit_moves + slot * moves_size);
        fprintf(stderr, "[roster] %s loaded in Edit %zu, slot %zu\n", wrestler.id.c_str(), slot / 8 + 1, slot % 8 + 1);
    }

    const auto sum = checksum(std::span(data).first(data.size() - 4));
    for (size_t i = 0; i < 4; ++i) {
        data[data.size() - 4 + i] = static_cast<uint8_t>(sum >> (24 - i * 8));
    }
    for (size_t i = 0; i < data.size(); ++i) {
        rdram[(bank + i) ^ 3] = data[i];
    }
    activated = true;
}
