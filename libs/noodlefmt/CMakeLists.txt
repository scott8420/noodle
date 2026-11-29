# noodlefmt -- Noodle's map format as a small library (M9, s013). Folio links
# it to read a .noodle; Noodle reads and writes map.json through it.
#
# Builds on its own (cmake -S libs/noodlefmt -B build-fmt) or as part of
# Noodle (add_subdirectory). Needs only C++20 and nlohmann/json (header-only):
# NOODLEFMT_JSON_DIR names the folder holding json.hpp; by default Noodle's
# vendored copy (../../third_party), else a system <nlohmann/json.hpp>.
cmake_minimum_required(VERSION 3.20)
project(noodlefmt VERSION 1.0.0 LANGUAGES CXX)

if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

set(NOODLEFMT_JSON_DIR "" CACHE PATH "Folder with json.hpp (nlohmann/json single header)")
if(NOT NOODLEFMT_JSON_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json.hpp")
        set(NOODLEFMT_JSON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/json.hpp")
        set(NOODLEFMT_JSON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party")
    else()
        find_path(NOODLEFMT_SYS_JSON nlohmann/json.hpp REQUIRED)
        # json.hpp is included as "json.hpp": point at the nlohmann/ folder.
        set(NOODLEFMT_JSON_DIR "${NOODLEFMT_SYS_JSON}/nlohmann")
    endif()
endif()

add_library(noodlefmt STATIC
    src/noodlefmt.cpp
    src/outline.cpp
)
target_include_directories(noodlefmt PUBLIC include)
# PRIVATE: nothing that includes noodlefmt.hpp inherits nlohmann/json.
target_include_directories(noodlefmt PRIVATE "${NOODLEFMT_JSON_DIR}")

add_executable(noodlefmt_test tests/noodlefmt_test.cpp)
target_link_libraries(noodlefmt_test PRIVATE noodlefmt)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
    add_test(NAME noodlefmt_test COMMAND noodlefmt_test)
    install(TARGETS noodlefmt ARCHIVE DESTINATION lib)
    install(DIRECTORY include/ DESTINATION include)
endif()
