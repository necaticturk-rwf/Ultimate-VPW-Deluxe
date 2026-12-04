#pragma once

#include <filesystem>
#include <string>

namespace custom_roster {
    bool install(const std::filesystem::path& manifest, std::string& message);
    bool prepare(std::string& message);
}
