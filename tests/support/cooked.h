#pragma once

#include <filesystem>

// The repository's assets cooked by this build, for tests that draw them. Up to date from the first call on.
std::filesystem::path cooked_assets();
