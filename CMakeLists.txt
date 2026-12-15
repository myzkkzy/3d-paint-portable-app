cmake_minimum_required(VERSION 3.25)

# LANGUAGES の C は stb の実装だけ（src/io・tests）
project(3DPPA VERSION 0.6.0 DESCRIPTION "Portable 3D texture painting application" LANGUAGES C CXX)

# プレリリースの接尾辞（例：rc.1）。正式リリースでは空にする（ADR-015）
#   project(VERSION) と vcpkg.json の version には X.Y.Z だけを書き、接尾辞はここで持つ。
#   リリース Workflow がタグ（vX.Y.Z-rc.N）と照合する。
set(PPA3D_VERSION_SUFFIX "")
if(PPA3D_VERSION_SUFFIX)
    set(PPA3D_VERSION_FULL "${PROJECT_VERSION}-${PPA3D_VERSION_SUFFIX}")
else()
    set(PPA3D_VERSION_FULL "${PROJECT_VERSION}")
endif()
message(STATUS "3DPPA version: ${PPA3D_VERSION_FULL}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

option(PPA3D_BUILD_TESTS "Build unit tests" ON)
# CI（windows-msvc-ci プリセット）だけ ON にする。ローカルの Debug では警告のまま
option(PPA3D_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# ---------------------------------------------------------------------------
# MSVC ツールセットの確認（CLAUDE.md の開発環境：MSVC 2022 v143）
#   vcpkg の依存ライブラリも cmake/vcpkg-triplets で v143 に固定している。
#   v145 など新しいツールセットでビルドした静的ライブラリは v143 でリンクできないため、
#   アプリ本体と依存ライブラリのツールセットを必ずそろえる。
# ---------------------------------------------------------------------------
option(PPA3D_ALLOW_OTHER_MSVC_TOOLSET "Allow MSVC toolsets other than v143" OFF)
if(MSVC AND NOT MSVC_TOOLSET_VERSION EQUAL 143)
    set(_ppa3d_toolset_msg
        "MSVC ツールセットが v${MSVC_TOOLSET_VERSION}（${CMAKE_CXX_COMPILER_VERSION}）です。"
        "このプロジェクトは v143（VS 2022）でビルドします。"
        "VS 2026 などを使う場合は VsDevCmd.bat に -vcvars_ver=14.44 を付けてください。"
    )
    if(PPA3D_ALLOW_OTHER_MSVC_TOOLSET)
        message(WARNING ${_ppa3d_toolset_msg})
    else()
        message(
            FATAL_ERROR
                ${_ppa3d_toolset_msg} " 承知の上で続ける場合は -DPPA3D_ALLOW_OTHER_MSVC_TOOLSET=ON を指定してください。"
        )
    endif()
endif()
message(STATUS "MSVC toolset: v${MSVC_TOOLSET_VERSION} (${CMAKE_CXX_COMPILER_VERSION})")

# ---------------------------------------------------------------------------
# 共通のコンパイル設定
# ---------------------------------------------------------------------------
add_library(ppa3d_compile_options INTERFACE)
if(MSVC)
    target_compile_options(
        ppa3d_compile_options
        INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc
    )
    target_compile_definitions(
        ppa3d_compile_options
        INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
    )
else()
    target_compile_options(ppa3d_compile_options INTERFACE -Wall -Wextra -Wpedantic)
endif()

# 警告をエラーにする（自前のターゲットだけ。ppa3d_compile_options をリンクしたものに効く）
#   vcpkg・Qt のヘッダは imported target の SYSTEM インクルードなので、
#   MSVC では /external:I＋/external:W0 で警告が出ず、ここでは失敗しない
if(PPA3D_WARNINGS_AS_ERRORS)
    if(MSVC)
        target_compile_options(ppa3d_compile_options INTERFACE /WX)
    else()
        target_compile_options(ppa3d_compile_options INTERFACE -Werror)
    endif()
    message(STATUS "Compiler warnings are treated as errors")
endif()

# ---------------------------------------------------------------------------
# 依存ライブラリ
#   Qt     : CMAKE_PREFIX_PATH（プリセットで QT_ROOT_DIR を設定）
#   その他 : vcpkg manifest（vcpkg.json）
#   Vulkan : ヘッダと関数の読み込みは volk（vcpkg）。ローダー（vulkan-1.dll）は実行時に読み込む
#            Vulkan SDK（環境変数 VULKAN_SDK）からは glslc だけを使う（#26。cmake/Ppa3dShaders.cmake で探す）
# ---------------------------------------------------------------------------
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Widgets)
qt_standard_project_setup()

find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED) # core/Log.cpp だけが使う（ADR-016）
find_package(mikktspace CONFIG REQUIRED) # core/Tangents.cpp だけが使う（ADR-034）
# volk の設定ファイルは既定で find_package(Vulkan) を呼び、見つからないと $ENV{VULKAN_SDK}/include を
# インクルードパスに足す。CI で入れる Vulkan SDK には include/ が無く configure が失敗するうえ、
# Vulkan のヘッダは vcpkg の vulkan-headers にそろえたいので、SDK を見に行かせない（#26）
set(VOLK_PULL_IN_VULKAN OFF)
find_package(volk CONFIG REQUIRED) # rhi/vulkan だけが使う
# VMA（GPU メモリの確保）。rhi/vulkan だけが使う。Vulkan のヘッダは volk と同じ vcpkg のものを使う（#28）
find_package(VulkanMemoryAllocator CONFIG REQUIRED)

# ビルド用のフォルダは shaders-build にする（shaders/ は実行ファイルの隣の .spv の置き場所なので混ぜない）
add_subdirectory(shaders shaders-build)
add_subdirectory(src)

if(PPA3D_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
