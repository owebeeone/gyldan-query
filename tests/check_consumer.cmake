# Builds and runs tests/consumer against gyldan-query as a consumer would.
#
#   MODE=package       install this build to a private prefix, then find_package
#   MODE=subdirectory  add_subdirectory the source tree
#
# Run by CTest; see tests/CMakeLists.txt for the variables it passes.
cmake_minimum_required(VERSION 3.25)

# A single-configuration build with no CMAKE_BUILD_TYPE has an empty
# configuration; build the consumer as Debug then.
if(NOT CONFIG)
    set(CONFIG Debug)
endif()
foreach(required MODE SOURCE_DIR PROJECT_BUILD_DIR WORK_DIR GENERATOR)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is not set")
    endif()
endforeach()

function(run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        list(JOIN ARGV " " command)
        message(FATAL_ERROR "failed (${result}): ${command}\n${output}")
    endif()
endfunction()

file(REMOVE_RECURSE ${WORK_DIR})

set(configure_args
    -S ${SOURCE_DIR}/tests/consumer
    -B ${WORK_DIR}/build
    -G ${GENERATOR}
    -DCMAKE_BUILD_TYPE=${CONFIG}
    -DGYLDAN_QUERY_CONSUMER_MODE=${MODE}
    "-DCMAKE_CXX_FLAGS=${CXX_FLAGS}"
    "-DCMAKE_EXE_LINKER_FLAGS=${LINKER_FLAGS}")
if(GENERATOR_PLATFORM)
    list(APPEND configure_args -A ${GENERATOR_PLATFORM})
endif()
if(GENERATOR_TOOLSET)
    list(APPEND configure_args -T ${GENERATOR_TOOLSET})
endif()
# An architecture list such as "arm64;x86_64" is one argument.
if(OSX_ARCHITECTURES)
    list(APPEND configure_args "-DCMAKE_OSX_ARCHITECTURES=${OSX_ARCHITECTURES}")
endif()
# Visual Studio and Xcode generators choose their own compiler.
if(CXX_COMPILER AND NOT GENERATOR MATCHES "^(Visual Studio|Xcode)")
    list(APPEND configure_args -DCMAKE_CXX_COMPILER=${CXX_COMPILER})
endif()

if(MODE STREQUAL "package")
    set(prefix ${WORK_DIR}/prefix)
    run(${CMAKE_COMMAND} --install ${PROJECT_BUILD_DIR} --config ${CONFIG} --prefix ${prefix})
    list(APPEND configure_args
        -DCMAKE_PREFIX_PATH=${prefix}
        -DGYLDAN_QUERY_EXPECTED_PREFIX=${prefix}
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF)
elseif(MODE STREQUAL "subdirectory")
    list(APPEND configure_args -DGYLDAN_QUERY_SOURCE_DIR=${SOURCE_DIR})
else()
    message(FATAL_ERROR "unknown MODE: ${MODE}")
endif()

run(${CMAKE_COMMAND} ${configure_args})
run(${CMAKE_COMMAND} --build ${WORK_DIR}/build --config ${CONFIG})
run(${CMAKE_CTEST_COMMAND} --test-dir ${WORK_DIR}/build -C ${CONFIG} --output-on-failure --no-tests=error)
message(STATUS "consumer (${MODE}, ${CONFIG}) built and ran")
