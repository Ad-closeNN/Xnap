cmake_minimum_required(VERSION 3.20)
project(Xnap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(xnap_core STATIC
    src/json.cpp
    src/fxtwitter_client.cpp
    src/svg_path.cpp
    src/renderer.cpp
)

target_include_directories(xnap_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(xnap_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN WINVER=0x0A00 _WIN32_WINNT=0x0A00)

if (MINGW)
    target_compile_options(xnap_core PRIVATE -Wall -Wextra -Wpedantic)
elseif (MSVC)
    target_compile_options(xnap_core PRIVATE /W4 /utf-8)
endif()

target_link_libraries(xnap_core PUBLIC
    d2d1
    dwrite
    windowscodecs
    winhttp
    ole32
    uuid
    shell32
)

# CLI executable
add_executable(xnap_cli src/cli_main.cpp)
set_target_properties(xnap_cli PROPERTIES OUTPUT_NAME "xnap-cli")
target_link_libraries(xnap_cli PRIVATE xnap_core)
if (MINGW)
    target_link_options(xnap_cli PRIVATE -static -s)
endif()

# Native Win32 + Direct2D GUI executable
add_executable(xnap_gui WIN32
    src/gui_main.cpp
    src/embedded_font.cpp
    src/app.rc
)
set_target_properties(xnap_gui PROPERTIES OUTPUT_NAME "Xnap")
target_link_libraries(xnap_gui PRIVATE
    xnap_core
    comctl32
    comdlg32
    dwmapi
    gdi32
    user32
    winmm
)
if (MINGW)
    target_compile_options(xnap_gui PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(xnap_gui PRIVATE -mwindows -static -s)
elseif (MSVC)
    target_compile_options(xnap_gui PRIVATE /W4 /utf-8)
endif()

enable_testing()
add_executable(xnap_tests tests/test_main.cpp src/embedded_font.cpp)
target_link_libraries(xnap_tests PRIVATE xnap_core)
if (MINGW)
    target_link_options(xnap_tests PRIVATE -static)
endif()
add_test(NAME xnap_tests COMMAND xnap_tests)
