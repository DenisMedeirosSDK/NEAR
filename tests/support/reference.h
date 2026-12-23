#pragma once

#include "assets/picture.h"

#include <string_view>

// Compares a picture with tests/images/<gpu>/<name>.png, because each GPU rounds in its own way. On failure
// the picture and the difference are left in .near/out/images/. A GPU without a folder there is skipped.
//
// NEAR_UPDATE_IMAGES=1 writes the references instead. Look at them before committing, and explain in the
// commit why they changed.
void check_reference(std::string_view name, const nr::assets::Picture& picture, std::string_view gpu);
