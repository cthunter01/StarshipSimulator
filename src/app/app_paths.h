#pragma once

#include <filesystem>

namespace StarshipSimulator
{

/// The program's own data, beside it: bin/data.
[[nodiscard]] std::filesystem::path dataDirectory();
/// SDL's per-user folder: ~/.local/share/StarshipSimulator/ on Linux, ~/Library/Application
/// Support/StarshipSimulator/ on macOS, %APPDATA%\StarshipSimulator\ on Windows.
[[nodiscard]] std::filesystem::path userDirectory();

}  // namespace StarshipSimulator
