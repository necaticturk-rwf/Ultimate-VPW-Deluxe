#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace wrestler_import {
    struct Entry {
        uint16_t id;
        uint16_t compact_id;
        std::string name;
        std::optional<unsigned> height_cm;
        std::optional<unsigned> weight_lb;
        uint16_t moves_file;
        uint16_t parameters_file;
        unsigned attire_count;
    };

    struct Roster {
        std::string_view game;
        std::string_view revision;
        std::string_view category;
        std::vector<Entry> entries;
    };

    struct Report {
        size_t ready = 0;
        size_t missing_profiles = 0;
        size_t rejected = 0;
        std::string first_issue;
    };

    std::string id_text(uint16_t id);
    std::optional<Roster> read_rom(const std::filesystem::path& path, std::string& error);
    std::optional<Report> import_profiles(const Roster& roster, std::span<const uint16_t> selected,
        const std::filesystem::path& path, std::string& error);
}
