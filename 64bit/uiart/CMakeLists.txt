# uiart/ - vp64uiart: upscales the game's interface art to fixed sizes from the player's own install (x64 tree only).
# The static library holds everything but main(); test_uiart is the unit-test program (ctest, and ASan via test_asan.py).
# Every later task adds its src/*.cpp to VP64UIART_SOURCES.
# SPDX-License-Identifier: GPL-3.0-or-later
set(C5R_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../render)
set(VP64UIART_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/args.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/texload.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/bcdecode.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/output.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/generate.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/candidates.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/atlasdb.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/upscale.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/resize.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/produce.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/package.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/store.cpp)
# The game file system of render/, compiled in with render's own warning set (render/CMakeLists.txt: /wd4100 under cl,
# -Wno-unused-parameter under clang-cl) and its UNICODE definitions.
set(VP64UIART_GAMEFS ${C5R_ROOT}/src/common/status.cpp
                     ${C5R_ROOT}/src/gamefs/fpk.cpp
                     ${C5R_ROOT}/src/gamefs/civ5pkg.cpp
                     ${C5R_ROOT}/src/gamefs/gamefiles.cpp
                     ${C5R_ROOT}/src/gamefs/dds.cpp)
add_library(uiart_lib STATIC ${VP64UIART_SOURCES} ${VP64UIART_GAMEFS} ${CMAKE_CURRENT_SOURCE_DIR}/include/vp64_uiart.h)
target_include_directories(uiart_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${C5R_ROOT}/include)
target_compile_definitions(uiart_lib PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601 _CRT_SECURE_NO_WARNINGS)
target_link_libraries(uiart_lib PUBLIC vp64fonts_lib d3d11)
if(MSVC)
    target_compile_options(uiart_lib PRIVATE /W4 /WX /utf-8)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set_source_files_properties(${VP64UIART_GAMEFS} PROPERTIES COMPILE_OPTIONS "/wd4100")
    else()
        set_source_files_properties(${VP64UIART_GAMEFS} PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")
    endif()
endif()
set_source_files_properties(${VP64UIART_GAMEFS} PROPERTIES COMPILE_DEFINITIONS "UNICODE;_UNICODE")
# SQLite for the later tasks' mod/database input (the amalgamation, with its own warning set).
include(${CMAKE_SOURCE_DIR}/deps/sqlite/c5sqlite.cmake)
c5_sqlite_into(uiart_lib)

add_executable(vp64uiart ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
target_link_libraries(vp64uiart PRIVATE uiart_lib)
if(MSVC)
    target_compile_options(vp64uiart PRIVATE /W4 /WX /utf-8)
endif()

add_executable(test_uiart ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_uiart.cpp ${CMAKE_CURRENT_SOURCE_DIR}/tests/synth_install.cpp)
target_include_directories(test_uiart PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(test_uiart PRIVATE uiart_lib)
if(MSVC)
    target_compile_options(test_uiart PRIVATE /W4 /WX /utf-8)
endif()
# Argument: a scratch folder inside the build tree (synthetic files only; nothing game-derived).
add_test(NAME test_uiart COMMAND test_uiart ${CMAKE_CURRENT_BINARY_DIR}/scratch)
set_tests_properties(test_uiart PROPERTIES TIMEOUT 600)
