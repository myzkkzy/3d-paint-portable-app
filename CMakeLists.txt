cmake_minimum_required(VERSION 3.25)

project(Paint3D
    VERSION 0.1.0
    DESCRIPTION "Portable 3D texture painting application"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(P3D_BUILD_TESTS "Build unit tests" ON)

# ---------------------------------------------------------------------------
# 共通のコンパイル設定
# ---------------------------------------------------------------------------
add_library(p3d_compile_options INTERFACE)
if(MSVC)
    target_compile_options(p3d_compile_options INTERFACE
        /W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc)
    target_compile_definitions(p3d_compile_options INTERFACE
        NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
else()
    target_compile_options(p3d_compile_options INTERFACE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# 依存ライブラリ
#   Qt     : CMAKE_PREFIX_PATH（プリセットで QT_ROOT_DIR を設定）
#   その他 : vcpkg manifest（vcpkg.json）
#   Vulkan : M1 で find_package(Vulkan REQUIRED COMPONENTS glslc) を追加する
# ---------------------------------------------------------------------------
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Widgets)
qt_standard_project_setup()

find_package(glm CONFIG REQUIRED)

add_subdirectory(src)

if(P3D_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
