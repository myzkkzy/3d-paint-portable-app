qt_add_executable(paint3d
    main.cpp
    MainWindow.h
    MainWindow.cpp
    PortableSettings.h
    PortableSettings.cpp
)

set_target_properties(paint3d PROPERTIES
    WIN32_EXECUTABLE ON
    OUTPUT_NAME "Paint3D")

target_link_libraries(paint3d PRIVATE
    p3d::core
    Qt6::Widgets
    p3d_compile_options)

# ---------------------------------------------------------------------------
# ポータブル配布: cmake --install <build> --prefix dist/paint3d
#   exe と同じフォルダに Qt の DLL / プラグインを配置する（windeployqt 相当）
# ---------------------------------------------------------------------------
install(TARGETS paint3d
    RUNTIME DESTINATION .
    BUNDLE DESTINATION .)

# Qt の既定（bin/ 配下）ではなく、exe と同じフォルダに DLL / プラグインを置く
qt_generate_deploy_script(
    TARGET paint3d
    OUTPUT_SCRIPT p3d_deploy_script
    CONTENT "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"$<TARGET_FILE_NAME:paint3d>\"
    BIN_DIR .
    LIB_DIR .
    PLUGINS_DIR .
    NO_TRANSLATIONS
)")
install(SCRIPT ${p3d_deploy_script})

# VC++ ランタイムをアプリと同じフォルダに置く（インストール不要にするため）
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
set(CMAKE_INSTALL_UCRT_LIBRARIES ON)
include(InstallRequiredSystemLibraries)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/licenses/ DESTINATION licenses)

# vcpkg の依存ライブラリのライセンス：各ポートの share/<port>/copyright を licenses/third-party/<port>.txt に置く
#   vcpkg は configure の最初（toolchain）でインストールするので、ここで一覧を取れる
#   テストだけで使うポートは配布物に入らないので除く
set(P3D_LICENSE_EXCLUDED_PORTS gtest)
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    file(GLOB _p3d_copyrights "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
    foreach(_copyright IN LISTS _p3d_copyrights)
        get_filename_component(_port_dir "${_copyright}" DIRECTORY)
        get_filename_component(_port "${_port_dir}" NAME)
        if(NOT _port IN_LIST P3D_LICENSE_EXCLUDED_PORTS)
            install(FILES "${_copyright}" DESTINATION licenses/third-party RENAME "${_port}.txt")
        endif()
    endforeach()
else()
    message(WARNING "VCPKG_INSTALLED_DIR が無いため、依存ライブラリのライセンスを配布物に入れられません")
endif()
