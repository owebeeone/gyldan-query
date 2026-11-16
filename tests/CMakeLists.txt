include(FetchContent)

# GoogleTest: an installed package if there is one; the pinned release is
# downloaded only when GYLDAN_QUERY_FETCH_GOOGLETEST is on, as the presets set it.
if(GYLDAN_QUERY_FETCH_GOOGLETEST)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG 52eb8108c5bdec04579160ae17225d66034bd723  # v1.17.0
        SYSTEM
        FIND_PACKAGE_ARGS NAMES GTest)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
else()
    find_package(GTest REQUIRED)
endif()
include(GoogleTest)

# BigInt is a consumer fixture only, never a Query runtime dependency.
if(NOT TARGET gyldan::bigint)
    find_package(gyldan-bigint CONFIG QUIET)
    if(NOT TARGET gyldan::bigint)
        set(GYLDAN_BIGINT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(GYLDAN_BIGINT_INSTALL OFF CACHE BOOL "" FORCE)
        if(EXISTS "${GYLDAN_DEPENDENCY_ROOT}/gyldan-bigint/CMakeLists.txt")
            add_subdirectory(${GYLDAN_DEPENDENCY_ROOT}/gyldan-bigint ${PROJECT_BINARY_DIR}/test-bigint)
        elseif(EXISTS "${PROJECT_SOURCE_DIR}/../gyldan-bigint/CMakeLists.txt")
            add_subdirectory(${PROJECT_SOURCE_DIR}/../gyldan-bigint ${PROJECT_BINARY_DIR}/test-bigint)
        else()
            message(FATAL_ERROR "Query binding tests require the test-only gyldan-bigint fixture")
        endif()
    endif()
endif()

# Every header compiles on its own.
file(GLOB_RECURSE public_headers CONFIGURE_DEPENDS
    RELATIVE ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/include/*.h)
set(header_check_sources "")
foreach(header IN LISTS public_headers)
    string(MAKE_C_IDENTIFIER ${header} header_id)
    set(check_source ${CMAKE_CURRENT_BINARY_DIR}/header_checks/${header_id}.cpp)
    file(CONFIGURE OUTPUT ${check_source} CONTENT "#include \"${header}\"\n")
    list(APPEND header_check_sources ${check_source})
endforeach()

add_executable(gyldan_query_tests
    condition_test.cpp
    binding_test.cpp
    key_space_test.cpp
    planner_test.cpp
    random_test.cpp
    traversal_test.cpp
    ${header_check_sources})
target_include_directories(gyldan_query_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gyldan_query_tests PRIVATE gyldan::query gyldan::bigint GTest::gtest_main)
set_target_properties(gyldan_query_tests PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(gyldan_query_tests PRIVATE /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /bigobj)
else()
    target_compile_options(gyldan_query_tests PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror)
endif()

gtest_discover_tests(gyldan_query_tests DISCOVERY_MODE PRE_TEST)

add_test(NAME SourceRules.NoPreprocessorConditionals
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_ROOT=${PROJECT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_source_rules.cmake)

# Consumers: the installed package through find_package, and the source tree
# through add_subdirectory. Each builds and runs tests/consumer with the same
# generator, compiler and flags as this build, and without test dependencies.
if(GYLDAN_QUERY_INSTALL)
    set(consumer_modes package subdirectory)
else()
    set(consumer_modes subdirectory)
endif()
foreach(mode IN LISTS consumer_modes)
    add_test(NAME Consumer.${mode}
        COMMAND ${CMAKE_COMMAND}
            -DMODE=${mode}
            -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
            -DPROJECT_BUILD_DIR=${PROJECT_BINARY_DIR}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/consumer-${mode}
            -DCONFIG=$<CONFIG>
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            "-DOSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DCXX_FLAGS=${CMAKE_CXX_FLAGS}"
            "-DLINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_consumer.cmake)
    set_tests_properties(Consumer.${mode} PROPERTIES TIMEOUT 900)
endforeach()
