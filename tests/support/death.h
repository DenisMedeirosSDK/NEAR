#pragma once

#include <string>
#include <string_view>

// Death tests run code that ends the process, so each case runs in a child copy of the test executable.
namespace death {

struct Outcome {
    int exit_code = 0;
    std::string output;
};

// Runs a case registered in death.cpp.
Outcome run(std::string_view case_name);

// Called by main. Returns true when this process is a child and the case has returned normally.
bool handle_child(int argc, char** argv);

} // namespace death
