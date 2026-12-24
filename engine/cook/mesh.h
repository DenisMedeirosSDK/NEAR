#pragma once

#include "assets/mesh.h"

namespace nr::cook {

// Joins equal vertices, makes simpler versions of the mesh, and orders everything for the caches of the GPU.
// The outline of an open mesh is never simplified, so parts that touch keep touching.
assets::Mesh make_mesh(const assets::MeshData& mesh, const assets::Cube& cube);

} // namespace nr::cook
