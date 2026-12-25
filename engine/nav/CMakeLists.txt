find_package(recastnavigation CONFIG REQUIRED)

# Recast builds the mesh and Detour finds paths in it; their headers stay inside nav.cpp.
near_module(nav
    SOURCES
        nav.cpp
    PUBLIC
        near::core
        near::sim
    PRIVATE
        near::physics
        RecastNavigation::Recast
        RecastNavigation::Detour
)
