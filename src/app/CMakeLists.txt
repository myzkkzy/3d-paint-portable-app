qt_add_executable(
    ppa3d_app
    main.cpp
    AutosaveStore.h
    AutosaveStore.cpp
    RecentFiles.h
    RecentFiles.cpp
    StartupOptions.h
    StartupOptions.cpp
    BrushPanel.h
    BrushPanel.cpp
    ChannelViewMenu.h
    ChannelViewMenu.cpp
    ColorPicker.h
    ColorPicker.cpp
    ExportNames.h
    ExportNames.cpp
    GpuMemory.h
    GpuMemory.cpp
    LayerPanel.h
    LayerPanel.cpp
    MainWindow.h
    MainWindow.cpp
    PanelScrollArea.h
    PanelScrollArea.cpp
    PortableSettings.h
    PortableSettings.cpp
    QtLogBridge.h
    QtLogBridge.cpp
    TextureExporter.h
    TextureExporter.cpp
    ModelTextureImport.h
    ModelTextureImport.cpp
    ProjectLoader.h
    ProjectLoader.cpp
    ProjectSaver.h
    ProjectSaver.cpp
)

set_target_properties(ppa3d_app PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME "3DPPA")

target_link_libraries(
    ppa3d_app
    PRIVATE
        ppa3d::core
        ppa3d::io
        ppa3d::render
        ppa3d::rhi_vulkan
        ppa3d::viewport
        Qt6::Widgets
        ppa3d_compile_options
)

# 実行ファイルの隣の shaders/ に .spv を作る（#26）
add_dependencies(ppa3d_app ppa3d_shaders)

# 環境光の HDRI（#107、ADR-073）。実行ファイルの隣の environments/ から読む。
#   ビルドフォルダからもそのまま起動できるよう、ビルドのたびに写す（配布物には下の install で入れる）
set(PPA3D_ENVIRONMENT_FILES ${CMAKE_SOURCE_DIR}/assets/environments/studio_small_09_1k.hdr)
add_custom_command(
    TARGET ppa3d_app
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:ppa3d_app>/environments
    COMMAND
        ${CMAKE_COMMAND} -E copy_if_different ${PPA3D_ENVIRONMENT_FILES}
        $<TARGET_FILE_DIR:ppa3d_app>/environments
    VERBATIM
)

# ---------------------------------------------------------------------------
# ポータブル配布: cmake --install <build> --prefix dist/3DPPA
#   exe と同じフォルダに Qt の DLL / プラグインを配置する（windeployqt 相当）
# ---------------------------------------------------------------------------
install(TARGETS ppa3d_app RUNTIME DESTINATION . BUNDLE DESTINATION .)

# Qt の既定（bin/ 配下）ではなく、exe と同じフォルダに DLL / プラグインを置く
#
# 3DPPA が使わないものは配らない（配布サイズとライセンス表記の対象を減らす。#43）
#   NO_COMPILER_RUNTIME     ：vc_redist.x64.exe を入れない（ランタイムの DLL は下の
#                             InstallRequiredSystemLibraries で exe の隣に置く）
#   --no-opengl-sw          ：opengl32sw.dll（Mesa のソフトウェア OpenGL）。描画は自前の Vulkan
#   --no-system-d3d-compiler / --no-system-dxc-compiler
#                           ：d3dcompiler_47.dll・dxcompiler.dll・dxil.dll（Qt RHI の D3D 用）
#   --skip-plugin-types     ：tls・networkinformation（ネットワーク）、generic（TUIO タッチ）、
#                             iconengines（SVG アイコン）
#   --exclude-plugins qsvg  ：SVG 画像の読み込み。これらを外すと Qt6Network・Qt6Svg も入らない
# 外したものが再び入ったら .github/scripts/verify-package.ps1 が失敗する
set(PPA3D_WINDEPLOYQT_OPTIONS
    "--no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler --skip-plugin-types tls,networkinformation,generic,iconengines --exclude-plugins qsvg"
)
qt_generate_deploy_script(
    TARGET ppa3d_app
    OUTPUT_SCRIPT ppa3d_deploy_script
    CONTENT
        "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"$<TARGET_FILE_NAME:ppa3d_app>\"
    BIN_DIR .
    LIB_DIR .
    PLUGINS_DIR .
    NO_TRANSLATIONS
    NO_COMPILER_RUNTIME
    DEPLOY_TOOL_OPTIONS ${PPA3D_WINDEPLOYQT_OPTIONS}
)"
)
install(SCRIPT ${ppa3d_deploy_script})

# VC++ ランタイムをアプリと同じフォルダに置く（インストール不要にするため）
#   UCRT（ucrtbase.dll・api-ms-win-*.dll）は Windows 10 以降の OS に含まれ、OS の版が優先して使われるので配らない
#   （対象 OS は Windows 10 / 11。requirements.md 2 章）
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
include(InstallRequiredSystemLibraries)

# 利用者向けの短い説明（動作要件・起動・操作・制限）。exe の隣に置く（#88）
install(FILES ${CMAKE_SOURCE_DIR}/packaging/README.txt DESTINATION .)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/licenses/ DESTINATION licenses)

install(FILES ${PPA3D_ENVIRONMENT_FILES} DESTINATION environments)

# vcpkg の依存ライブラリのライセンス：各ポートの share/<port>/copyright を licenses/third-party/<port>.txt に置く
#   vcpkg は configure の最初（toolchain）でインストールするので、ここで一覧を取れる
#   テストだけで使うポートは配布物に入らないので除く
set(PPA3D_LICENSE_EXCLUDED_PORTS gtest)
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    file(GLOB _ppa3d_copyrights "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
    foreach(_copyright IN LISTS _ppa3d_copyrights)
        get_filename_component(_port_dir "${_copyright}" DIRECTORY)
        get_filename_component(_port "${_port_dir}" NAME)
        if(NOT _port IN_LIST PPA3D_LICENSE_EXCLUDED_PORTS)
            install(FILES "${_copyright}" DESTINATION licenses/third-party RENAME "${_port}.txt")
        endif()
    endforeach()
else()
    message(WARNING "VCPKG_INSTALLED_DIR が無いため、依存ライブラリのライセンスを配布物に入れられません")
endif()
