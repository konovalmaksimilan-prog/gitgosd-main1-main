#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Maps the module bytes into an already-running 64-bit process.
// Does not create a file. The bytes are a PE32+ image (the larphop module).
struct ManualMapResult {
    bool ok = false;
    bool already = false;
    std::string error;
    std::vector<std::string> lines;
};

ManualMapResult manual_map_module(std::uint32_t pid, const std::vector<std::uint8_t>& bytes);
