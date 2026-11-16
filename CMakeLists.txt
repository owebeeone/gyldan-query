cmake_minimum_required(VERSION 3.25)

project(gyldan-query
    VERSION 0.1.0
    DESCRIPTION "Index key specs and zig-zag index traversal for query conditions"
    LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(GYLDAN_QUERY_BUILD_TESTS "Build the gyldan-query tests" ${PROJECT_IS_TOP_LEVEL})
option(GYLDAN_QUERY_INSTALL "Generate the gyldan-query install rules" ${PROJECT_IS_TOP_LEVEL})
option(GYLDAN_QUERY_FETCH_GOOGLETEST
    "Download the pinned GoogleTest release when no installed package is found (tests only)" OFF)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

# A workspace dependency: the target if a parent project already made it,
# else the sibling directory in the workspace, else an installed package.
# A sibling installs with this project, so an installed gyldan-query finds
# its dependencies in the same prefix.
function(gyldan_query_require target directory install_option)
    if(TARGET ${target})
        return()
    endif()
    set(sibling ${PROJECT_SOURCE_DIR}/../${directory})
    if(EXISTS ${sibling}/CMakeLists.txt)
        set(${install_option} ${GYLDAN_QUERY_INSTALL})
        add_subdirectory(${sibling} ${PROJECT_BINARY_DIR}/_workspace/${directory})
    else()
        find_package(${directory} 0.1 CONFIG REQUIRED)
    endif()
endfunction()
gyldan_query_require(gyldan::base gyldan-base GYLDAN_BASE_INSTALL)
gyldan_query_require(gyldan::key_encoding gyldan-key-encoding GYLDAN_KEY_ENCODING_INSTALL)

# The library: header-only templates.
add_library(gyldan_query INTERFACE)
add_library(gyldan::query ALIAS gyldan_query)
set_target_properties(gyldan_query PROPERTIES EXPORT_NAME query)
target_include_directories(gyldan_query INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(gyldan_query INTERFACE cxx_std_23)
target_link_libraries(gyldan_query INTERFACE gyldan::base gyldan::key_encoding)

if(GYLDAN_QUERY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(GYLDAN_QUERY_INSTALL)
    install(TARGETS gyldan_query EXPORT gyldan-query-targets)
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    set(config_dir ${CMAKE_INSTALL_DATADIR}/cmake/gyldan-query)
    install(EXPORT gyldan-query-targets
        NAMESPACE gyldan::
        DESTINATION ${config_dir})
    configure_package_config_file(cmake/gyldan-query-config.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/gyldan-query-config.cmake
        INSTALL_DESTINATION ${config_dir})
    write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/gyldan-query-config-version.cmake
        COMPATIBILITY SameMinorVersion
        ARCH_INDEPENDENT)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/gyldan-query-config.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/gyldan-query-config-version.cmake
        DESTINATION ${config_dir})
endif()
