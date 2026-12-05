#include "custom_roster.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include "json/json.hpp"
#include "librecomp/addresses.hpp"
#include "librecomp/game.hpp"
#include "roster_hooks.h"
#include "ultramodern/ultramodern.hpp"

extern "C" void func_80007238(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_800F40F0(uint8_t* rdram, recomp_context* ctx);

namespace {
    constexpr std::string_view format = "vpw64deluxe-caw-1";
    constexpr size_t wrestlers_per_group = 8;
    constexpr size_t max_groups = 2;
    constexpr size_t max_wrestlers = max_groups * wrestlers_per_group;
    constexpr size_t appearance_size = 0xD7;
    constexpr size_t moves_size = 0xB8;
    constexpr size_t attire_count = 4;
    constexpr unsigned native_attire_size = 0x3E;
    constexpr unsigned native_moves_size = 0xC0;
    constexpr unsigned group_size = 0x38;
    constexpr unsigned stock_groups = 17;
    constexpr uint32_t id4_base = 0x0E01;
    constexpr uint32_t id2_base = 0x83;
    constexpr uint32_t stock_groups_address = 0x800A4510;
    constexpr uint32_t custom_groups_address = stock_groups_address + stock_groups * group_size;
    constexpr gpr selector_mode_address = S32(0x80179060);
    constexpr gpr selected_wrestler_address = S32(0x800A4166u);
    constexpr gpr selected_group_address = S32(0x800A4168u);
    constexpr gpr selected_group_record_address = S32(0x800A4180u);
    constexpr std::streamoff max_manifest_size = 8192;
    static_assert(id2_base + max_wrestlers <= 0x100);
    static_assert(7 + attire_count * 51 + 4 == appearance_size);
    static_assert(12 + moves_size - 4 == native_moves_size);

    struct Wrestler {
        std::string id;
        std::string name;
        std::array<uint8_t, appearance_size> appearance;
        std::array<uint8_t, moves_size> moves;
        gpr native_appearance = 0;
        gpr native_moves = 0;
    };

    // The launcher publishes the library before start_game wakes the game thread.
    // Native addresses are initialized and used by the game thread.
    std::vector<Wrestler> active_wrestlers;
    gpr guest_groups = 0;
    unsigned guest_group_count = 0;
    std::array<unsigned, 4> logged_actions{};

    size_t custom_index(gpr id, uint32_t first_id) {
        return static_cast<uint32_t>(id) - first_id;
    }

    const Wrestler* find_wrestler(gpr id, uint32_t first_id) {
        const auto index = custom_index(id, first_id);
        return guest_groups && index < active_wrestlers.size() ? &active_wrestlers[index] : nullptr;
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
            error = "The custom roster holds up to 16 wrestlers. Move a wrestler folder out of the library to make room.";
            return false;
        }
        if (report_rejected_library && rejected && wrestlers.empty()) {
            error = "The wrestler library contains no usable manifests. See debug.log for the rejected files.";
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
        return u8"custom-rosters/" + std::u8string(reinterpret_cast<const char8_t*>(hex.data()));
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
    if (const auto existing = std::ranges::find(current, wrestler.id, &Wrestler::id); existing != current.end()) {
        if (existing->appearance == wrestler.appearance && existing->moves == wrestler.moves && existing->name == wrestler.name) {
            message = wrestler.name + " is already ready. Press Play and open Exhibition to use the custom groups.";
            return true;
        }
        message = "A different wrestler is already installed with this ID.";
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
    message = wrestler.name + " is ready. Press Play and open Exhibition to use the custom groups.";
    fprintf(stderr, "[roster] installed %s\n", wrestler.id.c_str());
    return true;
}

custom_roster::Preparation custom_roster::prepare(std::string& message) {
    std::vector<Wrestler> wrestlers;
    if (!read_library(wrestlers, message, true)) {
        return Preparation::Failed;
    }
    if (wrestlers.empty()) {
        return Preparation::Empty;
    }
    auto subfolder = save_subfolder(wrestlers);
    const auto saves = recomp::get_config_path() / "saves";
    const auto profile_path = saves / subfolder;
    std::error_code ec;
    std::filesystem::create_directories(profile_path, ec);
    if (ec) {
        log_rejected(profile_path, ec.message());
        message = "The separate custom roster save folder could not be created.";
        return Preparation::Failed;
    }
    constexpr auto filename = "tanooki.vpw64deluxe.bin";
    const auto standard_save = saves / filename;
    const auto profile_save = profile_path / filename;
    if (!std::filesystem::exists(profile_save, ec) && !ec && std::filesystem::exists(standard_save, ec)) {
        std::filesystem::copy_file(standard_save, profile_save, std::filesystem::copy_options::skip_existing, ec);
    }
    if (ec) {
        log_rejected(profile_save, ec.message());
        message = "The current Deluxe save could not be copied into the custom roster profile.";
        return Preparation::Failed;
    }
    ultramodern::set_initial_save_subfolder(std::move(subfolder));
    active_wrestlers = std::move(wrestlers);
    fprintf(stderr, "[roster] prepared %zu installed wrestler(s)\n", active_wrestlers.size());
    return Preparation::Ready;
}

// Decode the additional slots next to the stock loader, using independent guest storage.
void vpw64dx_init_roster(uint8_t* rdram, recomp_context* ctx) {
    if (active_wrestlers.empty() || guest_groups) {
        return;
    }
    const auto count = active_wrestlers.size();
    const auto groups = (count + wrestlers_per_group - 1) / wrestlers_per_group;
    constexpr auto slot_size = attire_count * native_attire_size + native_moves_size;
    // Round up the scratch space for native word accesses made by the decoder.
    const gpr storage = allocate_guest(rdram, groups * group_size + count * slot_size + 0xE0);
    if (!storage) {
        fprintf(stderr, "[roster] guest memory allocation failed\n");
        return;
    }
    const gpr slots = storage + groups * group_size;
    const gpr packed = slots + count * slot_size;

    for (size_t group = 0; group < groups; ++group) {
        const gpr record = storage + group * group_size;
        const size_t first = group * wrestlers_per_group;
        const size_t members = std::min(wrestlers_per_group, count - first);
        for (size_t position = 0; position < members; ++position) {
            const size_t index = first + position;
            auto& wrestler = active_wrestlers[index];
            wrestler.native_appearance = slots + index * slot_size;
            wrestler.native_moves = wrestler.native_appearance + attire_count * native_attire_size;
            unpack_wrestler(rdram, ctx, wrestler, packed);
            MEM_HU(position * 4, record) = id4_base + index;
            MEM_HU(position * 4 + 2, record) = id2_base + index;
            fprintf(stderr, "[roster] %s loaded in Custom %zu, slot %zu (ID %04X)\n",
                wrestler.id.c_str(), group + 1, position + 1, id4_base + static_cast<unsigned>(index));
        }
        MEM_HU(0x20, record) = static_cast<uint16_t>(members);
        const std::array<uint8_t, 9> label = {'C', 'U', 'S', 'T', 'O', 'M', ' ', uint8_t('1' + group), 0};
        write_guest(rdram, record + 0x22, label);
    }
    guest_group_count = static_cast<unsigned>(groups);
    guest_groups = storage;
}

void vpw64dx_roster_select_initial_group(uint8_t* rdram, gpr screen) {
    // These two screens share the normal match wrestler selector. Other selectors
    // use different mode flags and must keep their stock initial group.
    static bool selected = false;
    if (!guest_groups || selected || (screen != 0x13 && screen != 0x14) || MEM_W(0, selector_mode_address) != 0) {
        return;
    }
    MEM_H(0, selected_wrestler_address) = 0;
    MEM_H(0, selected_group_address) = stock_groups;
    MEM_W(0, selected_group_record_address) = guest_groups;
    selected = true;
    fprintf(stderr, "[roster] selected Custom 1 when opening wrestler selection\n");
}

unsigned vpw64dx_roster_group_limit(uint8_t* rdram) {
    if (!guest_group_count) {
        return stock_groups;
    }
    // Edit and Controller Pak selectors have their own stock group rules.
    return stock_groups + (MEM_W(0, selector_mode_address) == 0 ? guest_group_count : 0);
}

gpr vpw64dx_roster_group_address(gpr address) {
    const uint32_t offset = static_cast<uint32_t>(address) - custom_groups_address;
    return offset < guest_group_count * group_size ? guest_groups + offset : address;
}

int vpw64dx_roster_group_member(recomp_context* ctx, int short_id) {
    const uint32_t group = static_cast<uint32_t>(ctx->r4) - stock_groups;
    const auto position = static_cast<uint32_t>(ctx->r5);
    if (group >= guest_group_count) {
        return 0;
    }
    const size_t index = group * wrestlers_per_group + position;
    ctx->r2 = position < wrestlers_per_group && index < active_wrestlers.size()
        ? (short_id ? id2_base : id4_base) + index : 0;
    return 1;
}

int vpw64dx_roster_lookup(recomp_context* ctx, unsigned kind) {
    const uint32_t first_id = kind == VPW_ROSTER_ID4 || kind == VPW_ROSTER_APPEARANCE_ID2 ||
        kind == VPW_ROSTER_MOVES_ID2 ? id2_base : id4_base;
    const auto* wrestler = find_wrestler(ctx->r4, first_id);
    if (!wrestler) {
        return 0;
    }
    const auto index = custom_index(ctx->r4, first_id);
    const auto group = stock_groups + index / wrestlers_per_group;
    switch (kind) {
        case VPW_ROSTER_ID4: ctx->r2 = id4_base + index; break;
        case VPW_ROSTER_ID2: ctx->r2 = id2_base + index; break;
        case VPW_ROSTER_GROUP: ctx->r2 = group; break;
        case VPW_ROSTER_POSITION: ctx->r2 = (group << 8) | (index % wrestlers_per_group); break;
        case VPW_ROSTER_UNLOCK: ctx->r2 = 0; break;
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

void vpw64dx_roster_match_enter(uint8_t* rdram, gpr player_ids) {
    if (!guest_groups) {
        return;
    }
    logged_actions.fill(0);
    for (unsigned player = 0; player < logged_actions.size(); ++player) {
        const auto id = MEM_HU(player * 2, player_ids);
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
        fprintf(stderr, "[roster] selector opened Custom %u\n", group - stock_groups + 1);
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
    const auto id = MEM_HU(player * 2, S32(0x800B5CC0u));
    if (const auto* wrestler = find_wrestler(id, id4_base)) {
        ++logged_actions[player];
        fprintf(stderr, "[roster] ring action player %u: %s (%04X)\n", player + 1, wrestler->id.c_str(), action);
    }
}
