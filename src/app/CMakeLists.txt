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
