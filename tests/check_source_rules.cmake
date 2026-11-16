# Fails if project code uses a preprocessor conditional (C++ coding standard
# rule 6). Run as: cmake -DSOURCE_ROOT=<repository> -P check_source_rules.cmake
cmake_minimum_required(VERSION 3.25)

if(NOT SOURCE_ROOT)
    message(FATAL_ERROR "SOURCE_ROOT is not set")
endif()

file(GLOB_RECURSE sources LIST_DIRECTORIES false
    ${SOURCE_ROOT}/include/*.h
    ${SOURCE_ROOT}/include/*.hpp
    ${SOURCE_ROOT}/tests/*.h
    ${SOURCE_ROOT}/tests/*.cpp)
list(LENGTH sources source_count)
if(source_count EQUAL 0)
    message(FATAL_ERROR "no sources found under ${SOURCE_ROOT}: the check would pass vacuously")
endif()

set(violations "")
foreach(source IN LISTS sources)
    file(STRINGS ${source} lines
        REGEX "^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|elifdef|elifndef|else|endif)([^A-Za-z0-9_]|$)")
    foreach(line IN LISTS lines)
        list(APPEND violations "${source}: ${line}")
    endforeach()
endforeach()

if(violations)
    list(JOIN violations "\n" report)
    message(FATAL_ERROR "preprocessor conditionals are not allowed:\n${report}")
endif()
message(STATUS "checked ${source_count} sources: no preprocessor conditionals")
