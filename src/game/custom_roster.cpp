#include "custom_roster.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "json/json.hpp"
#include "librecomp/addresses.hpp"
#include "librecomp/files.hpp"
#include "librecomp/game.hpp"
#include "roster_hooks.h"
#include "ultramodern/error_handling.hpp"
#include "ultramodern/ultramodern.hpp"

extern "C" void func_80007238(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_800F40F0(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_80006F5C(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_80007004(uint8_t* rdram, recomp_context* ctx);

namespace {
    constexpr std::string_view format = "vpw64deluxe-caw-1";
    constexpr std::string_view import_format = "vpw64deluxe-caw-2";
    constexpr std::string_view registry_format = "vpw64deluxe-roster-1";
    constexpr std::string_view import_registry_format = "vpw64deluxe-roster-2";
    constexpr std::string_view asset_format = "deluxe-rom";
    constexpr size_t wrestlers_per_group = 8;
    constexpr unsigned stock_groups = 17;
    // The selector stores the group in the low five bits of its header.
    constexpr unsigned group_limit = 32;
    constexpr unsigned max_groups = group_limit - stock_groups;
    constexpr size_t max_wrestlers = max_groups * wrestlers_per_group;
    constexpr size_t appearance_size = 0xD7;
    constexpr size_t moves_size = 0xB8;
    constexpr size_t attire_count = 4;
    constexpr unsigned native_attire_size = 0x3E;
    constexpr unsigned native_moves_size = 0xC0;
    constexpr unsigned minimum_height_cm = 150;
    constexpr unsigned minimum_weight_kg = 70;
    constexpr size_t native_appearance_size = attire_count * native_attire_size;
    constexpr size_t native_slot_size = native_appearance_size + native_moves_size;
    constexpr unsigned group_size = 0x38;
    constexpr unsigned group_label_offset = 0x22;
    constexpr size_t max_category_length = 12;
    constexpr unsigned result_size = 10;
    constexpr uint32_t id4_base = 0x0E01;
    constexpr uint32_t id2_base = 0x83;
    constexpr uint32_t stock_groups_address = 0x800A4510;
    constexpr uint32_t custom_groups_address = stock_groups_address + stock_groups * group_size;
    constexpr gpr selector_mode_address = S32(0x80179060);
    constexpr gpr selected_wrestler_address = S32(0x800A4166u);
    constexpr gpr selected_group_address = S32(0x800A4168u);
    constexpr gpr selected_group_record_address = S32(0x800A4180u);
    constexpr gpr stock_picker_address = S32(0x80178FD8u);
    constexpr gpr save_buffer_address = S32(0x80108CC0u);
    constexpr gpr match_wrestler_ids_address = S32(0x800B5CC0u);
    constexpr std::streamoff max_manifest_size = 8192;
    static_assert(id2_base + max_wrestlers <= 0xFF); // 0xFF is reserved in Deluxe saves.
    static_assert(7 + attire_count * 51 + 4 == appearance_size);
    static_assert(12 + moves_size - 4 == native_moves_size);
    static_assert(max_category_length + 4 <= group_size - group_label_offset); // Page suffix and null.

    struct Source {
        std::string game;
        std::string revision;
        std::string wrestler_id;
        uint32_t conversion_version;

        bool same_wrestler(const Source& other) const {
            return game == other.game && revision == other.revision && wrestler_id == other.wrestler_id;
        }

        bool operator==(const Source&) const = default;
    };

    struct Wrestler {
        std::string id;
        std::string name;
        std::string category;
        std::optional<Source> source;
        std::array<uint8_t, appearance_size> appearance;
        std::array<uint8_t, moves_size> moves;
        std::array<uint8_t, result_size> results{};
        std::vector<uint8_t> edit;
        gpr native_appearance = 0;
        gpr native_moves = 0;
        int position = -1;
    };

    struct RosterPage {
        std::string label;
        std::vector<unsigned> members;
    };

    struct SavedReference {
        unsigned id;
        unsigned fingerprint;
    };
    using SavedReferences = std::map<unsigned, SavedReference>;
    // Match history and the saved event use seven-bit wrestler references.
    // Keep full IDs beside the cartridge save and match them to its encoded records.
    SavedReferences saved_references;
    bool results_changed = false;
    bool references_changed = false;

    // The launcher publishes the library before start_game wakes the game thread.
    // Native addresses are initialized and used by the game thread.
    // Registry order is the permanent identity. The visible pages can change independently.
    std::vector<Wrestler> registry;
    std::vector<unsigned> visible_slots;
    std::vector<RosterPage> roster_pages;
    gpr guest_groups = 0;
    gpr guest_picker = 0;
    unsigned guest_group_count = 0;
    std::array<unsigned, 4> logged_actions{};

    size_t custom_index(gpr id, uint32_t first_id) {
        return static_cast<uint32_t>(id) - first_id;
    }

    Wrestler* find_wrestler(gpr id, uint32_t first_id) {
        const auto index = custom_index(id, first_id);
        return guest_groups && index < registry.size() ? &registry[index] : nullptr;
    }

    gpr allocate_guest(uint8_t* rdram, size_t size) {
        auto* storage = static_cast<uint8_t*>(recomp::alloc(rdram, size));
        if (!storage) {
            return 0;
        }
        std::fill_n(storage, size, 0);
        return S32(0x80000000u + static_cast<uint32_t>(storage - rdram));
    }

    void write_guest(uint8_t* rdram, gpr destination, std::span<const uint8_t> bytes) {
        for (size_t i = 0; i < bytes.size(); ++i) {
            MEM_B(i, destination) = bytes[i];
        }
    }

    void unpack_wrestler(uint8_t* rdram, recomp_context* ctx, Wrestler& wrestler, gpr packed) {
        write_guest(rdram, packed, wrestler.appearance);
        for (size_t variant = 0; variant < attire_count; ++variant) {
            const size_t offset = 7 + variant * 51;
            const gpr attire = wrestler.native_appearance + variant * native_attire_size;
            const gpr packed_attire = packed + offset;
            recomp_context decoder = *ctx;
            decoder.r4 = attire;
            decoder.r5 = packed_attire + 21;
            decoder.r6 = 24;
            func_80007238(rdram, &decoder);
            decoder = *ctx;
            decoder.r4 = attire + 0x19;
            decoder.r5 = packed_attire + 39;
            decoder.r6 = 14;
            func_80007238(rdram, &decoder);
            write_guest(rdram, attire + 0x29, std::span(wrestler.appearance).subspan(offset, 21));
            MEM_B(0x28, attire) = wrestler.appearance[offset + 50];
        }

        recomp_context decoder = *ctx;
        decoder.r4 = packed;
        decoder.r5 = wrestler.native_moves;
        func_800F40F0(rdram, &decoder);
        write_guest(rdram, wrestler.native_moves + 0x0C, std::span(wrestler.moves).first(moves_size - 4));
    }

    std::filesystem::path library_path() {
        return recomp::get_config_path() / "wrestlers";
    }

    std::filesystem::path registry_path() {
        return library_path() / "registry.json";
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

    void set_profile_size(Wrestler& wrestler, const custom_roster::ImportProfile& profile) {
        // The native profile decoder reads a 7-bit height, then an 8-bit weight, LSB first.
        auto& record = wrestler.appearance;
        unsigned fields = record[0] | (record[1] << 8);
        if (profile.height_cm && *profile.height_cm >= minimum_height_cm && *profile.height_cm <= minimum_height_cm + 0x7F) {
            fields = (fields & ~0x7Fu) | (*profile.height_cm - minimum_height_cm);
        }
        if (profile.weight_kg && *profile.weight_kg >= minimum_weight_kg && *profile.weight_kg <= minimum_weight_kg + 0xFF) {
            fields = (fields & ~0x7F80u) | ((*profile.weight_kg - minimum_weight_kg) << 7);
        }
        record[0] = static_cast<uint8_t>(fields);
        record[1] = static_cast<uint8_t>(fields >> 8);
        const auto sum = checksum(std::span(record).first(appearance_size - 4));
        for (size_t i = 0; i < 4; ++i) {
            record[appearance_size - 4 + i] = static_cast<uint8_t>(sum >> (24 - 8 * i));
        }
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

    std::string encode_hex(std::span<const uint8_t> bytes) {
        constexpr std::string_view digits = "0123456789abcdef";
        std::string out;
        out.reserve(bytes.size() * 2);
        for (const auto byte : bytes) {
            out.push_back(digits[byte >> 4]);
            out.push_back(digits[byte & 0xF]);
        }
        return out;
    }

    bool valid_id(std::string_view id) {
        // Avoid names Windows reserves for devices, even on a different development OS.
        return id.starts_with("caw-") && id.size() > 4 && id.size() <= 48 &&
            std::ranges::all_of(id, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
            });
    }

    bool decode_source(const nlohmann::json& json, Wrestler& out) {
        if (!json.contains("category") || !json["category"].is_string() ||
            !json.contains("asset_source") || !json["asset_source"].is_string() ||
            std::string_view(json["asset_source"].get_ref<const std::string&>()) != asset_format ||
            !json.contains("source") || !json["source"].is_object()) {
            return false;
        }
        out.category = json["category"].get<std::string>();
        if (out.category.empty() || out.category.size() > max_category_length || out.category == "CUSTOM" ||
            !std::ranges::all_of(out.category, [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
            })) {
            return false;
        }

        const auto& source = json["source"];
        const auto valid_key = [&](const char* key) {
            if (!source.contains(key) || !source[key].is_string()) {
                return false;
            }
            const auto& value = source[key].get_ref<const std::string&>();
            return !value.empty() && value.size() <= 48 && std::ranges::all_of(value, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
            });
        };
        if (!valid_key("game") || !valid_key("revision") || !valid_key("wrestler_id") ||
            !source.contains("conversion_version") || !source["conversion_version"].is_number_unsigned()) {
            return false;
        }
        const auto version = source["conversion_version"].get<uint64_t>();
        if (version == 0 || version > UINT32_MAX) {
            return false;
        }
        out.source = Source{source["game"].get<std::string>(), source["revision"].get<std::string>(),
            source["wrestler_id"].get<std::string>(), static_cast<uint32_t>(version)};
        return true;
    }

    bool decode_manifest(const nlohmann::json& json, Wrestler& out, std::string& error) {
        const auto has_text = [&](const char* key) {
            return json.contains(key) && json[key].is_string();
        };
        if (!json.is_object() || !has_text("format") ||
            !has_text("id") || !has_text("name") || !has_text("appearance") || !has_text("moves")) {
            error = "This file is not a Deluxe custom wrestler manifest.";
            return false;
        }
        const std::string_view version = json["format"].get_ref<const std::string&>();
        if (version != format && version != import_format) {
            error = "This wrestler manifest version is unsupported.";
            return false;
        }
        if (version == import_format && !decode_source(json, out)) {
            error = "The wrestler needs a category, a valid source identity and Deluxe ROM asset references.";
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

    nlohmann::json encode_manifest(const Wrestler& wrestler) {
        nlohmann::json record = {
            {"format", wrestler.source ? import_format : format}, {"id", wrestler.id}, {"name", wrestler.name},
            {"appearance", encode_hex(wrestler.appearance)}, {"moves", encode_hex(wrestler.moves)},
        };
        if (wrestler.source) {
            const auto& source = *wrestler.source;
            record["category"] = wrestler.category;
            record["asset_source"] = asset_format;
            record["source"] = {{"game", source.game}, {"revision", source.revision}, {"wrestler_id", source.wrestler_id},
                {"conversion_version", source.conversion_version}};
        }
        return record;
    }

    const Wrestler* find_source(std::span<const Wrestler> slots, const Wrestler& wrestler) {
        if (!wrestler.source) {
            return nullptr;
        }
        const auto existing = std::ranges::find_if(slots, [&](const Wrestler& slot) {
            return slot.source && slot.source->same_wrestler(*wrestler.source);
        });
        return existing == slots.end() ? nullptr : &*existing;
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
        return decode_manifest(nlohmann::json::parse(contents, nullptr, false), out, error);
    }

    void log_rejected(const std::filesystem::path& path, const std::string& error) {
        const auto name = path.u8string();
        fprintf(stderr, "[roster] %s: %s\n", reinterpret_cast<const char*>(name.c_str()), error.c_str());
    }

    bool read_library(std::vector<Wrestler>& wrestlers, std::string& error, bool report_rejected_library = false) {
        std::error_code ec;
        const auto root = library_path();
        if (!std::filesystem::exists(root, ec) && !ec) {
            return true;
        }
        bool rejected = false;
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
                rejected = true;
                continue;
            }
            if (it->path().filename() != wrestler.id) {
                log_rejected(manifest, "The folder name must match the wrestler ID.");
                rejected = true;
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
            error = "The custom roster holds up to " + std::to_string(max_wrestlers) + " wrestlers.";
            return false;
        }
        if (report_rejected_library && rejected && wrestlers.empty()) {
            error = "The wrestler library contains no usable manifests. See debug.log for the rejected files.";
            return false;
        }
        std::ranges::sort(wrestlers, {}, &Wrestler::id);
        return true;
    }

    std::u8string legacy_save_subfolder(std::span<const Wrestler> wrestlers) {
        // The original preview assigned slots in manifest order and hashed that list.
        uint64_t hash = 14695981039346656037ull;
        for (const auto& wrestler : wrestlers) {
            for (const unsigned char c : wrestler.id) {
                hash = (hash ^ c) * 1099511628211ull;
            }
            hash *= 1099511628211ull; // A zero byte separates IDs.
        }
        std::array<char, 17> hex{};
        std::to_chars(hex.data(), hex.data() + hex.size() - 1, hash, 16);
        return u8"custom-rosters/" + std::u8string(reinterpret_cast<const char8_t*>(hex.data()));
    }

    bool decode_registry(std::ifstream& input, std::vector<Wrestler>& slots, SavedReferences& references) {
        const auto json = nlohmann::json::parse(input, nullptr, false);
        if (!json.is_object() || !json.contains("format") || !json["format"].is_string() ||
            !json.contains("slots") || !json["slots"].is_array() || json["slots"].size() > max_wrestlers) {
            return false;
        }
        const std::string_view version = json["format"].get_ref<const std::string&>();
        if (version != registry_format && version != import_registry_format) {
            return false;
        }
        std::vector<Wrestler> decoded;
        for (const auto& slot : json["slots"]) {
            Wrestler wrestler;
            std::string issue;
            if (!decode_manifest(slot, wrestler, issue) ||
                (wrestler.source && version != import_registry_format) ||
                std::ranges::find(decoded, wrestler.id, &Wrestler::id) != decoded.end() || find_source(decoded, wrestler)) {
                return false;
            }
            if (slot.contains("edit")) {
                wrestler.edit.resize(native_slot_size);
                if (!slot["edit"].is_string() || !decode_hex(slot["edit"].get_ref<const std::string&>(), wrestler.edit)) {
                    return false;
                }
            }
            if (slot.contains("results") && (!slot["results"].is_string() ||
                !decode_hex(slot["results"].get_ref<const std::string&>(), wrestler.results))) {
                return false;
            }
            decoded.push_back(std::move(wrestler));
        }
        SavedReferences decoded_references;
        if (json.contains("references")) {
            const auto& list = json["references"];
            if (!list.is_array() || list.size() > 256) {
                return false;
            }
            for (const auto& item : list) {
                if (!item.is_array() || item.size() != 3 ||
                    !std::ranges::all_of(item, [](const auto& value) { return value.is_number_unsigned(); })) {
                    return false;
                }
                const auto key = item[0].get<uint64_t>();
                const auto id = item[1].get<uint64_t>();
                const auto fingerprint = item[2].get<uint64_t>();
                if (key >= (0x8000u << 6) || id < id2_base || id >= id2_base + decoded.size() || fingerprint > UINT32_MAX ||
                    !decoded_references.emplace(static_cast<unsigned>(key), SavedReference{static_cast<unsigned>(id),
                        static_cast<unsigned>(fingerprint)}).second) {
                    return false;
                }
            }
        }
        slots = std::move(decoded);
        references = std::move(decoded_references);
        return true;
    }

    bool read_registry(std::vector<Wrestler>& slots, SavedReferences& references, std::string& error) {
        const auto path = registry_path();
        auto input = recomp::open_input_file_with_backup(path);
        if (input && decode_registry(input, slots, references)) {
            return true;
        }
        auto backup = recomp::open_input_backup_file(path);
        if (backup && decode_registry(backup, slots, references)) {
            fprintf(stderr, "[roster] recovered the registry from its backup\n");
            return true;
        }
        std::error_code ec;
        if (!input.is_open() && !backup.is_open() && !std::filesystem::exists(path, ec) && !ec) {
            auto backup_path = path;
            backup_path += ".bak";
            if (!std::filesystem::exists(backup_path, ec) && !ec) {
                return true;
            }
        }
        error = "The custom roster registry and its backup could not be read. Keep your wrestler and save folders when restoring a copy of the registry.";
        log_rejected(path, error);
        return false;
    }

    bool write_registry(const std::vector<Wrestler>& slots) {
        auto records = nlohmann::json::array();
        bool has_sources = false;
        for (const auto& wrestler : slots) {
            auto record = encode_manifest(wrestler);
            has_sources |= wrestler.source.has_value();
            if (!wrestler.edit.empty()) {
                record["edit"] = encode_hex(wrestler.edit);
            }
            if (std::ranges::any_of(wrestler.results, [](uint8_t byte) { return byte != 0; })) {
                record["results"] = encode_hex(wrestler.results);
            }
            records.push_back(std::move(record));
        }
        auto references = nlohmann::json::array();
        for (const auto& [key, value] : saved_references) {
            references.push_back({key, value.id, value.fingerprint});
        }
        const auto path = registry_path();
        auto output = recomp::open_output_file_with_backup(path);
        output << nlohmann::json{{"format", has_sources ? import_registry_format : registry_format}, {"slots", std::move(records)},
            {"references", std::move(references)}}.dump(2) << '\n';
        output.close();
        if (!output) {
            return false;
        }
        // Replace the registry atomically. The save references must never see a half-written ID table.
        std::error_code ec;
        auto temp = path;
        temp += ".temp";
        std::filesystem::rename(temp, path, ec);
        if (ec) {
            return false;
        }
        auto backup = path;
        backup += ".bak";
        auto pending_backup = backup;
        pending_backup += ".temp";
        std::filesystem::copy_file(path, pending_backup, std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec) {
            std::filesystem::rename(pending_backup, backup, ec);
        }
        if (ec) {
            log_rejected(backup, ec.message());
        }
        return true;
    }

    bool merge_library(std::vector<Wrestler>& slots, std::span<const Wrestler> library, bool& changed, std::string& error) {
        for (const auto& wrestler : library) {
            const auto existing = std::ranges::find(slots, wrestler.id, &Wrestler::id);
            const auto* source_owner = find_source(slots, wrestler);
            if (source_owner && source_owner->id != wrestler.id) {
                error = "This wrestler source is already assigned to " + source_owner->id + ".";
                return false;
            }
            if (existing == slots.end()) {
                if (slots.size() == max_wrestlers) {
                    error = "Every persistent custom ID has been assigned. A previously installed wrestler keeps its ID in saved events.";
                    return false;
                }
                slots.push_back(wrestler);
                changed = true;
                continue;
            }
            if (existing->source.has_value() != wrestler.source.has_value() ||
                (existing->source && !existing->source->same_wrestler(*wrestler.source))) {
                error = "Wrestler ID " + wrestler.id + " is assigned to a different source.";
                return false;
            }
            if (existing->appearance != wrestler.appearance || existing->moves != wrestler.moves ||
                existing->name != wrestler.name || existing->category != wrestler.category || existing->source != wrestler.source) {
                existing->appearance = wrestler.appearance;
                existing->moves = wrestler.moves;
                existing->name = wrestler.name;
                existing->category = wrestler.category;
                existing->source = wrestler.source;
                changed = true;
            }
        }
        return true;
    }

    bool plan_pages(std::span<const Wrestler> slots, std::span<const Wrestler> library,
                    std::vector<RosterPage>& pages, std::string& error) {
        std::map<std::string_view, std::vector<unsigned>> categories;
        for (unsigned index = 0; index < slots.size(); ++index) {
            const auto& wrestler = slots[index];
            if (std::ranges::find(library, wrestler.id, &Wrestler::id) != library.end()) {
                categories[wrestler.category].push_back(index);
            }
        }
        // An empty category sorts first, retaining the original CUSTOM pages and their order.
        for (const auto& [category, members] : categories) {
            for (size_t first = 0; first < members.size(); first += wrestlers_per_group) {
                if (pages.size() == max_groups) {
                    error = "The wrestler categories need more than the 15 additional roster pages supported by Deluxe.";
                    return false;
                }
                const auto page_number = first / wrestlers_per_group + 1;
                std::string label = category.empty() ? "CUSTOM" : std::string(category);
                if (category.empty() || page_number > 1) {
                    label += " " + std::to_string(page_number);
                }
                const auto last = std::min(first + wrestlers_per_group, members.size());
                pages.push_back({std::move(label), {members.begin() + first, members.begin() + last}});
            }
        }
        return true;
    }

    std::string page_log_label(const RosterPage& page) {
        return page.label.starts_with("CUSTOM ") ? "Custom" + page.label.substr(6) : page.label;
    }

    uint32_t save_record_offset(uint8_t* rdram, gpr record) {
        return static_cast<uint32_t>(record - MEM_W(0, save_buffer_address));
    }

    unsigned save_record_fingerprint(uint8_t* rdram, gpr record) {
        uint32_t hash = 2166136261u;
        for (size_t i = 0; i < 9; ++i) {
            hash = (hash ^ MEM_BU(i, record)) * 16777619u;
        }
        return hash;
    }

    bool install_wrestler(Wrestler wrestler, std::string contents, std::string& message) {
        std::vector<Wrestler> current;
        if (!read_library(current, message)) {
            return false;
        }
        if (const auto existing = std::ranges::find(current, wrestler.id, &Wrestler::id); existing != current.end()) {
            const bool same_source = wrestler.source && existing->source && existing->source->same_wrestler(*wrestler.source);
            const bool same_legacy_record = !wrestler.source && !existing->source &&
                existing->appearance == wrestler.appearance && existing->moves == wrestler.moves && existing->name == wrestler.name;
            if (same_source || same_legacy_record) {
                message = existing->name + " is already ready. Press Play to use the custom roster.";
                return true;
            }
            message = "A different wrestler is already installed with this ID.";
            return false;
        }
        if (const auto* existing = find_source(current, wrestler)) {
            message = existing->name + " is already ready. Press Play to use the custom roster.";
            return true;
        }
        std::vector<Wrestler> assigned;
        SavedReferences references;
        bool changed = false;
        if (!read_registry(assigned, references, message) || !merge_library(assigned, current, changed, message)) {
            return false;
        }
        if (const auto* saved = find_source(assigned, wrestler)) {
            // A hidden wrestler keeps its original destination ID and data when it is restored.
            wrestler = *saved;
            contents = encode_manifest(wrestler).dump(2) + '\n';
        }
        current.push_back(wrestler);
        std::vector<RosterPage> pages;
        if (!merge_library(assigned, std::span(current).last(1), changed, message) ||
            !plan_pages(assigned, current, pages, message)) {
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
        message = wrestler.name + " is ready. Press Play to use the custom roster.";
        fprintf(stderr, "[roster] installed %s\n", wrestler.id.c_str());
        return true;
    }
}

bool custom_roster::install(const std::filesystem::path& manifest, std::string& message) {
    Wrestler wrestler;
    std::string contents;
    if (!read_manifest(manifest, wrestler, contents, message)) {
        log_rejected(manifest, message);
        return false;
    }
    return install_wrestler(std::move(wrestler), std::move(contents), message);
}

bool custom_roster::install(std::string_view manifest, const ImportProfile& profile, std::string& message) {
    auto json = nlohmann::json::parse(manifest, nullptr, false);
    Wrestler wrestler;
    if (!decode_manifest(json, wrestler, message)) {
        return false;
    }

    // Join verified source metadata to an explicitly supplied profile. The profile's
    // playable name, appearance parts and moves remain those selected by its author.
    json["format"] = import_format;
    json["id"] = profile.destination_id;
    json["category"] = profile.category;
    json["asset_source"] = asset_format;
    json["source"] = {{"game", profile.game}, {"revision", profile.revision},
        {"wrestler_id", profile.source_id}, {"conversion_version", 1u}};
    if (!decode_manifest(json, wrestler, message)) {
        return false;
    }
    set_profile_size(wrestler, profile);
    auto converted = encode_manifest(wrestler).dump(2) + '\n';
    return install_wrestler(std::move(wrestler), std::move(converted), message);
}

custom_roster::Preparation custom_roster::prepare(std::string& message) {
    std::vector<Wrestler> wrestlers;
    std::vector<Wrestler> slots;
    if (!read_library(wrestlers, message, true) || !read_registry(slots, saved_references, message)) {
        return Preparation::Failed;
    }
    if (wrestlers.empty() && slots.empty()) {
        return Preparation::Empty;
    }

    auto subfolder = std::u8string(u8"custom-rosters/registry");
    const auto saves = recomp::get_config_path() / "saves";
    const auto profile_path = saves / subfolder;
    constexpr auto filename = "tanooki.vpw64deluxe.bin";
    const auto legacy_save = saves / legacy_save_subfolder(wrestlers) / filename;
    const auto profile_save = profile_path / filename;
    std::error_code ec;
    bool changed = false;
    std::vector<RosterPage> pages;
    if (!merge_library(slots, wrestlers, changed, message) || !plan_pages(slots, wrestlers, pages, message)) {
        return Preparation::Failed;
    }
    if (changed && !write_registry(slots)) {
        message = "The persistent custom roster registry could not be saved. Check the game folder permissions and available disk space.";
        log_rejected(registry_path(), message);
        return Preparation::Failed;
    }
    std::filesystem::create_directories(profile_path, ec);
    if (ec) {
        log_rejected(profile_path, ec.message());
        message = "The separate custom roster save folder could not be created.";
        return Preparation::Failed;
    }
    if (!std::filesystem::exists(profile_save, ec) && !ec) {
        const auto seed = std::filesystem::exists(legacy_save, ec) ? legacy_save : saves / filename;
        if (!ec && std::filesystem::exists(seed, ec)) {
            std::filesystem::copy_file(seed, profile_save, std::filesystem::copy_options::skip_existing, ec);
        }
    }
    if (ec) {
        log_rejected(profile_save, ec.message());
        message = "The current Deluxe save could not be copied into the custom roster profile.";
        return Preparation::Failed;
    }
    ultramodern::set_initial_save_subfolder(std::move(subfolder));
    visible_slots.clear();
    for (size_t page = 0; page < pages.size(); ++page) {
        const auto& members = pages[page].members;
        for (size_t row = 0; row < members.size(); ++row) {
            const auto index = members[row];
            slots[index].position = static_cast<int>(page * wrestlers_per_group + row);
            visible_slots.push_back(index);
        }
    }
    roster_pages = std::move(pages);
    registry = std::move(slots);
    fprintf(stderr, "[roster] prepared %zu installed wrestler(s) across %zu assigned IDs\n", visible_slots.size(), registry.size());
    return Preparation::Ready;
}

// Decode the additional slots next to the stock loader, using independent guest storage.
void vpw64dx_init_roster(uint8_t* rdram, recomp_context* ctx) {
    if (registry.empty() || guest_groups) {
        return;
    }
    const auto groups = roster_pages.size();
    // Round up the scratch space for native word accesses made by the decoder.
    const gpr storage = allocate_guest(rdram,
        groups * group_size + group_limit * sizeof(uint16_t) + registry.size() * native_slot_size + 0xE0);
    if (!storage) {
        fprintf(stderr, "[roster] guest memory allocation failed\n");
        return;
    }
    guest_picker = storage + groups * group_size;
    const gpr slots = guest_picker + group_limit * sizeof(uint16_t);
    const gpr packed = slots + registry.size() * native_slot_size;
    for (size_t index = 0; index < registry.size(); ++index) {
        auto& wrestler = registry[index];
        wrestler.native_appearance = slots + index * native_slot_size;
        wrestler.native_moves = wrestler.native_appearance + native_appearance_size;
        if (wrestler.edit.empty()) {
            unpack_wrestler(rdram, ctx, wrestler, packed);
        } else {
            write_guest(rdram, wrestler.native_appearance, wrestler.edit);
            fprintf(stderr, "[roster] restored edit for %s (ID %04X, height %u cm)\n", wrestler.id.c_str(),
                id4_base + static_cast<unsigned>(index), minimum_height_cm + MEM_HU(0, wrestler.native_moves));
        }
    }

    for (size_t group = 0; group < groups; ++group) {
        const gpr record = storage + group * group_size;
        const auto& page = roster_pages[group];
        const auto log_label = page_log_label(page);
        for (size_t position = 0; position < page.members.size(); ++position) {
            const auto index = page.members[position];
            const auto& wrestler = registry[index];
            MEM_HU(position * 4, record) = id4_base + index;
            MEM_HU(position * 4 + 2, record) = id2_base + index;
            fprintf(stderr, "[roster] %s loaded in %s, slot %zu (ID %04X)\n",
                wrestler.id.c_str(), log_label.c_str(), position + 1, id4_base + index);
        }
        MEM_HU(0x20, record) = static_cast<uint16_t>(page.members.size());
        write_guest(rdram, record + group_label_offset, {reinterpret_cast<const uint8_t*>(page.label.c_str()), page.label.size() + 1});
    }
    guest_group_count = static_cast<unsigned>(groups);
    guest_groups = storage;
}

void vpw64dx_roster_select_initial_group(uint8_t* rdram, gpr screen) {
    // These two screens share the normal match wrestler selector. Other selectors
    // use different mode flags and must keep their stock initial group.
    static bool selected = false;
    if (!guest_group_count || selected || (screen != 0x13 && screen != 0x14) || MEM_W(0, selector_mode_address) != 0) {
        return;
    }
    MEM_H(0, selected_wrestler_address) = 0;
    MEM_H(0, selected_group_address) = stock_groups;
    MEM_W(0, selected_group_record_address) = guest_groups;
    selected = true;
    fprintf(stderr, "[roster] selected %s when opening wrestler selection\n", page_log_label(roster_pages.front()).c_str());
}

unsigned vpw64dx_roster_group_limit(uint8_t* rdram) {
    // Stable relocation mode writes the native stable table. It cannot use a custom destination.
    return MEM_W(0, selector_mode_address) == 0x82 ? stock_groups : stock_groups + guest_group_count;
}

gpr vpw64dx_roster_group_address(gpr address) {
    const uint32_t offset = static_cast<uint32_t>(address) - custom_groups_address;
    return offset < guest_group_count * group_size ? guest_groups + offset : address;
}

gpr vpw64dx_roster_picker_address(gpr address) {
    return guest_picker ? guest_picker + (address - stock_picker_address) : address;
}

unsigned vpw64dx_roster_short_limit() {
    return id2_base + static_cast<unsigned>(registry.size());
}

unsigned vpw64dx_roster_result_size(unsigned stock_size) {
    return registry.empty() ? stock_size : vpw64dx_roster_short_limit() * result_size;
}

void vpw64dx_roster_load_results(uint8_t* rdram, gpr table) {
    if (!guest_groups) {
        return;
    }
    for (size_t index = 0; index < registry.size(); ++index) {
        write_guest(rdram, table + (id2_base + index) * result_size, registry[index].results);
    }
}

void vpw64dx_roster_save_results(uint8_t* rdram, gpr table) {
    if (!guest_groups) {
        return;
    }
    for (size_t index = 0; index < registry.size(); ++index) {
        auto& results = registry[index].results;
        const gpr record = table + (id2_base + index) * result_size;
        for (size_t i = 0; i < results.size(); ++i) {
            const uint8_t byte = MEM_BU(i, record);
            results_changed |= results[i] != byte;
            results[i] = byte;
        }
    }
}

void vpw64dx_roster_write_saved_id(uint8_t* rdram, recomp_context* ctx) {
    if (guest_groups && ctx->r5 == 7) {
        const auto offset = save_record_offset(rdram, ctx->r6);
        const auto bit = static_cast<unsigned>(MEM_W(0, ctx->r7));
        if (offset <= 0x8000 - 9 && bit < 64) {
            const auto key = (offset << 6) | bit;
            if (find_wrestler(ctx->r4, id2_base)) {
                saved_references[key] = {static_cast<unsigned>(ctx->r4), 0};
                references_changed = true;
                ctx->r4 = 0; // Legacy saves use zero when a position is empty.
            } else {
                references_changed |= saved_references.erase(key) != 0;
            }
        }
    }
    func_80006F5C(rdram, ctx);
}

void vpw64dx_roster_read_saved_id(uint8_t* rdram, recomp_context* ctx) {
    const bool narrow = guest_groups && ctx->r4 == 7;
    const auto record = ctx->r5;
    const auto bit = narrow ? static_cast<unsigned>(MEM_W(0, ctx->r6)) : 0;
    func_80007004(rdram, ctx);
    if (!narrow || ctx->r2 != 0 || bit >= 64) {
        return;
    }
    const auto offset = save_record_offset(rdram, record);
    if (offset <= 0x8000 - 9) {
        const auto it = saved_references.find((offset << 6) | bit);
        if (it != saved_references.end() && it->second.fingerprint == save_record_fingerprint(rdram, record)) {
            ctx->r2 = it->second.id;
        }
    }
}

void vpw64dx_roster_seal_references(uint8_t* rdram, gpr record) {
    if (!guest_groups) {
        return;
    }
    const auto offset = save_record_offset(rdram, record);
    if (offset <= 0x8000 - 9) {
        const auto key = offset << 6;
        for (auto it = saved_references.lower_bound(key); it != saved_references.end() && it->first < key + 64; ++it) {
            it->second.fingerprint = save_record_fingerprint(rdram, record);
        }
    }
}

void vpw64dx_roster_flush_results() {
    if (!results_changed && !references_changed) {
        return;
    }
    if (write_registry(registry)) {
        results_changed = false;
        references_changed = false;
    } else {
        constexpr auto message = "The custom wrestler results could not be saved. Check that the game folder is writable and has free disk space.";
        log_rejected(registry_path(), message);
        ultramodern::error_handling::message_box(message);
    }
}

gpr vpw64dx_roster_random_id(uint8_t* rdram, gpr random, gpr stock_id) {
    if (vpw64dx_roster_group_limit(rdram) == stock_groups) {
        return stock_id;
    }
    // This selector samples 0..98 before checking unlocked wrestlers and duplicates.
    constexpr unsigned stock_candidates = 99;
    const auto choice = static_cast<uint32_t>(random) % (stock_candidates + visible_slots.size());
    return choice < stock_candidates ? choice : id2_base + visible_slots[choice - stock_candidates];
}

int vpw64dx_roster_owns_id(gpr id) {
    return custom_index(id, id4_base) < max_wrestlers;
}

int vpw64dx_roster_group_member(recomp_context* ctx, int short_id) {
    const uint32_t group = static_cast<uint32_t>(ctx->r4) - stock_groups;
    const auto position = static_cast<uint32_t>(ctx->r5);
    if (static_cast<uint32_t>(ctx->r4) >= group_limit || static_cast<uint32_t>(ctx->r4) < stock_groups) {
        return 0;
    }
    ctx->r2 = group < roster_pages.size() && position < roster_pages[group].members.size()
        ? (short_id ? id2_base : id4_base) + roster_pages[group].members[position] : 0;
    return 1;
}

int vpw64dx_roster_lookup(recomp_context* ctx, unsigned kind) {
    const uint32_t first_id = kind == VPW_ROSTER_ID4 || kind == VPW_ROSTER_GROUP_ID2 ||
        kind == VPW_ROSTER_APPEARANCE_ID2 || kind == VPW_ROSTER_MOVES_ID2 ? id2_base : id4_base;
    const auto* wrestler = find_wrestler(ctx->r4, first_id);
    if (!wrestler) {
        return 0;
    }
    const auto index = custom_index(ctx->r4, first_id);
    const auto position = static_cast<unsigned>(std::max(0, wrestler->position));
    const auto group = wrestler->position >= 0 ? stock_groups + position / wrestlers_per_group : 0;
    switch (kind) {
        case VPW_ROSTER_ID4: ctx->r2 = id4_base + index; break;
        case VPW_ROSTER_ID2: ctx->r2 = id2_base + index; break;
        case VPW_ROSTER_GROUP:
        case VPW_ROSTER_GROUP_ID2: ctx->r2 = group; break;
        case VPW_ROSTER_POSITION: ctx->r2 = (group << 8) | (position % wrestlers_per_group); break;
        case VPW_ROSTER_UNLOCK:
        case VPW_ROSTER_EDITOR_CLASS: ctx->r2 = 0; break;
        case VPW_ROSTER_APPEARANCE_ID4:
        case VPW_ROSTER_APPEARANCE_ID2:
            ctx->r2 = wrestler->native_appearance + (ctx->r5 & (attire_count - 1)) * native_attire_size;
            break;
        case VPW_ROSTER_MOVES_ID4:
        case VPW_ROSTER_MOVES_ID2:
            ctx->r2 = wrestler->native_moves;
            break;
    }
    return 1;
}

int vpw64dx_roster_copy(uint8_t* rdram, recomp_context* ctx, int copy_moves) {
    if (!vpw64dx_roster_lookup(ctx, copy_moves ? VPW_ROSTER_MOVES_ID4 : VPW_ROSTER_APPEARANCE_ID4)) {
        return 0;
    }
    const unsigned size = copy_moves ? native_moves_size : native_attire_size;
    const gpr destination = copy_moves ? ctx->r5 : ctx->r6;
    for (unsigned i = 0; i < size; ++i) {
        MEM_B(i, destination) = MEM_B(i, ctx->r2);
    }
    return 1;
}

int vpw64dx_roster_copy_names(uint8_t* rdram, gpr id) {
    const auto* wrestler = find_wrestler(id, id4_base);
    if (!wrestler) {
        return 0;
    }
    // The native editor shares the wrestler's name and short name across all attires.
    for (size_t variant = 1; variant < attire_count; ++variant) {
        for (size_t byte = 0; byte < 0x28; ++byte) {
            MEM_B(byte, wrestler->native_appearance + variant * native_attire_size) = MEM_B(byte, wrestler->native_appearance);
        }
    }
    return 1;
}

int vpw64dx_roster_save(uint8_t* rdram, recomp_context* ctx) {
    auto* wrestler = find_wrestler(ctx->r4, id4_base);
    if (!wrestler) {
        return 0;
    }
    std::vector<uint8_t> staged(native_slot_size);
    for (size_t byte = 0; byte < staged.size(); ++byte) {
        staged[byte] = MEM_BU(byte, wrestler->native_appearance);
    }
    ctx->r2 = 0;
    if (staged != wrestler->edit) {
        wrestler->edit.swap(staged);
        if (write_registry(registry)) {
            fprintf(stderr, "[roster] saved edit for %s (ID %04X, height %u cm)\n", wrestler->id.c_str(),
                static_cast<unsigned>(ctx->r4), minimum_height_cm + MEM_HU(0, wrestler->native_moves));
        } else {
            wrestler->edit.swap(staged);
            ctx->r2 = S32(-1);
            constexpr auto message = "The wrestler edit could not be saved. Check that the game folder is writable and has free disk space.";
            log_rejected(registry_path(), message);
            ultramodern::error_handling::message_box(message);
        }
    }
    return 1;
}

int vpw64dx_roster_match_setup(recomp_context* ctx) {
    const auto* wrestler = find_wrestler(ctx->r7, id4_base);
    if (!wrestler) {
        return 0;
    }
    ctx->r18 = wrestler->native_moves;
    ctx->r3 = wrestler->native_appearance + (ctx->r5 & (attire_count - 1)) * native_attire_size;
    fprintf(stderr, "[roster] match setup %s (ID %04X, attire %u)\n", wrestler->id.c_str(),
        static_cast<unsigned>(ctx->r7), static_cast<unsigned>(ctx->r5 & (attire_count - 1)) + 1);
    return 1;
}

void vpw64dx_roster_match_enter(uint8_t* rdram) {
    if (!guest_groups) {
        return;
    }
    logged_actions.fill(0);
    for (unsigned player = 0; player < logged_actions.size(); ++player) {
        const auto id = MEM_HU(player * 2, match_wrestler_ids_address);
        if (const auto* wrestler = find_wrestler(id, id4_base)) {
            fprintf(stderr, "[roster] match player %u: %s (ID %04X)\n", player + 1, wrestler->id.c_str(), unsigned(id));
        }
    }
}

void vpw64dx_roster_note_group(uint8_t* rdram) {
    if (!guest_groups) {
        return;
    }
    static int previous_group = -1;
    const int group = MEM_HU(0, selected_group_address);
    if (group == previous_group) {
        return;
    }
    previous_group = group;
    if (static_cast<unsigned>(group) >= stock_groups && static_cast<unsigned>(group) < stock_groups + guest_group_count) {
        fprintf(stderr, "[roster] selector opened %s\n", page_log_label(roster_pages[group - stock_groups]).c_str());
    }
}

void vpw64dx_roster_note_cursor(uint8_t* rdram, gpr screen, gpr cursor, gpr row) {
    static const bool trace = std::getenv("WCW_ROSTER_TEST") != nullptr;
    if (!trace || !guest_group_count || cursor >= 12 || static_cast<uint32_t>(row) < 0x80000400u ||
        static_cast<uint32_t>(row) >= 0x807FF000u) {
        return;
    }
    const auto mode = static_cast<unsigned>(MEM_W(0, selector_mode_address));
    const auto group = unsigned(MEM_HU(0, selected_group_address));
    const auto id = unsigned(MEM_HU(0x62, row));
    static std::array<unsigned, 5> previous{};
    const std::array state = {static_cast<unsigned>(screen), mode, group, static_cast<unsigned>(cursor), id};
    if (state != previous) {
        previous = state;
        fprintf(stderr, "[roster] cursor screen=%02X mode=%02X group=%u row=%u ID=%04X\n",
            state[0], mode, group, state[3], id);
    }
}

void vpw64dx_roster_note_editor(uint8_t* rdram, gpr id) {
    if (const auto* wrestler = find_wrestler(id, id4_base)) {
        fprintf(stderr, "[roster] opened editor for %s (ID %04X, height %u cm)\n", wrestler->id.c_str(),
            static_cast<unsigned>(id), minimum_height_cm + MEM_HU(0, wrestler->native_moves));
    }
}

void vpw64dx_roster_note_action(uint8_t* rdram, gpr fighter, unsigned action) {
    static const bool trace_input = std::getenv("WCW_INPUT_LOG") != nullptr;
    constexpr uint32_t first_fighter = 0x8016C450;
    constexpr uint32_t fighter_stride = 0x314;
    const auto offset = static_cast<uint32_t>(fighter) - first_fighter;
    const auto player = offset / fighter_stride;
    if (!guest_groups || !trace_input || player >= logged_actions.size() || offset % fighter_stride ||
        logged_actions[player] >= 24) {
        return;
    }
    const auto id = MEM_HU(player * 2, match_wrestler_ids_address);
    if (const auto* wrestler = find_wrestler(id, id4_base)) {
        ++logged_actions[player];
        fprintf(stderr, "[roster] ring action player %u: %s (%04X)\n", player + 1, wrestler->id.c_str(), action);
    }
}
