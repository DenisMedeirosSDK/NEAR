#pragma once

#include <filesystem>

// What tells apart two test programs running at the same time.
int process_id();

// Folder that belongs to one test and disappears with it. Unique per process, so presets can be tested in
// parallel.
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::filesystem::path operator/(const char* name) const { return path_ / name; }

private:
    std::filesystem::path path_;
};
