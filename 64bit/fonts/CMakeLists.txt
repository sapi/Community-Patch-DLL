# fonts/ - vp64fonts: rebuilds the game's interface fonts at 2x from the player's own install (x64 tree only).
# The static library holds everything but main(); test_fonts is the unit-test program (ctest, and ASan via test_asan.py).
# SPDX-License-Identifier: GPL-3.0-or-later
set(VP64FONTS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/fpk.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/dds.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/imageops.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/ggxml.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/effects.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/outline.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/fit.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/placement.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/sha256.cpp
                      ${CMAKE_CURRENT_SOURCE_DIR}/src/generate.cpp)
add_library(vp64fonts_lib STATIC ${VP64FONTS_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/include/vp64_fonts.h)
target_include_directories(vp64fonts_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(vp64fonts_lib PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601 _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(vp64fonts_lib PRIVATE /W4 /WX /utf-8)
endif()

add_executable(vp64fonts ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
target_link_libraries(vp64fonts PRIVATE vp64fonts_lib)
if(MSVC)
    target_compile_options(vp64fonts PRIVATE /W4 /WX /utf-8)
endif()

add_executable(test_fonts ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_fonts.cpp ${CMAKE_CURRENT_SOURCE_DIR}/tests/synth_font.cpp)
target_include_directories(test_fonts PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(test_fonts PRIVATE vp64fonts_lib)
if(MSVC)
    target_compile_options(test_fonts PRIVATE /W4 /WX /utf-8)
endif()
# Argument: a scratch folder inside the build tree (synthetic files only; nothing game-derived).
add_test(NAME test_fonts COMMAND test_fonts ${CMAKE_CURRENT_BINARY_DIR}/scratch)
set_tests_properties(test_fonts PROPERTIES TIMEOUT 600)
