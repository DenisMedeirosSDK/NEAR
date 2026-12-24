// The scene's shader without clusters: every pixel adds every light. For tests/render/clusters_test.cpp.

#define NEAR_EVERY_LIGHT
#include "../../engine/render/shaders/scene.slang"
