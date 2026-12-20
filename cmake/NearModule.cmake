# near_module(<name> SOURCES <files> [PUBLIC <targets>] [PRIVATE <targets>])
#
# Static library for engine/<name>, linked as near::<name> and included as "name/header.h".
# Dependencies are listed here and nowhere else, so this call documents the module's place in the layers.
function(near_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;PUBLIC;PRIVATE")
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "near_module(${name}): unexpected ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    add_library(near_${name} STATIC ${ARG_SOURCES})
    add_library(near::${name} ALIAS near_${name})
    target_include_directories(near_${name} PUBLIC "${PROJECT_SOURCE_DIR}/engine")
    target_link_libraries(near_${name} PUBLIC ${ARG_PUBLIC} PRIVATE near_options ${ARG_PRIVATE})
    target_compile_definitions(near_${name} PUBLIC NR_ASSERTS=$<IF:$<CONFIG:Release>,0,1>)
endfunction()
