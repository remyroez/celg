// Headless checks of the sample's use of celg.
#pragma once

#include <string>

namespace cui {

// Returns the process exit code.
int run_headless_smoke(const std::string &font_path);

} // namespace cui
