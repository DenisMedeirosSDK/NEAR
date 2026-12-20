#define DOCTEST_CONFIG_IMPLEMENT
#include "core/assert.h"
#include "support/death.h"

#include <doctest/doctest.h>

int main(int argc, char** argv) {
    nr::disable_crash_dialogs();
    if (death::handle_child(argc, argv)) {
        return 0;
    }
    return doctest::Context(argc, argv).run();
}
