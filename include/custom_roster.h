#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace custom_roster {
    enum class Preparation { Empty, Ready, Failed };

    struct ImportProfile {
        std::string_view destination_id;
        std::string_view category;
        std::string_view game;
        std::string_view revision;
        std::string_view source_id;
        std::optional<unsigned> height_cm;
        std::optional<unsigned> weight_kg;
    };

    bool install(const std::filesystem::path& manifest, std::string& message);
    // This entry point consumes a complete, caller-supplied Deluxe profile.
    bool install(std::string_view manifest, const ImportProfile& profile, std::string& message);
    Preparation prepare(std::string& message);
}
