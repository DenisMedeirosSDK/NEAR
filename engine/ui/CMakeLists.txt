find_package(RmlUi CONFIG REQUIRED)

near_module(ui
    SOURCES
        check.cpp
        rml_data.cpp
        rml_problems.cpp
        rml_render.cpp
        ui.cpp
    PUBLIC
        near::assets
        near::core
        near::data
        near::render
    PRIVATE
        RmlUi::RmlUi
)
