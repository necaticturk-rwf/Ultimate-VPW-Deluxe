#pragma once

#include <filesystem>
#include <string>

namespace custom_roster {
    enum class Preparation { Empty, Ready, Failed };

    bool install(const std::filesystem::path& manifest, std::string& message);
    Preparation prepare(std::string& message);
}
