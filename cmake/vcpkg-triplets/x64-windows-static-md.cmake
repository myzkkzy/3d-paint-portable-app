# vcpkg 標準の x64-windows-static-md に、ツールセットの固定を加えたオーバーレイ triplet（#7）。
# CMakePresets.json の VCPKG_OVERLAY_TRIPLETS で読み込む。
# 依存ライブラリを静的リンクするため、アプリ本体と同じ v143 でビルドしないとリンクできない。
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_PROVIDED_FORTRAN ON)

set(VCPKG_PLATFORM_TOOLSET v143)

# spdlog のファイル名を wchar_t にする（#46、ADR-016）。
#   ポータブル版は日本語を含むフォルダにも展開されるため、exe の隣の logs/ を
#   ANSI コードページの fopen ではなく _wfopen で開く必要がある。
#   この設定は機能（feature）ではなく triplet でしか指定できない（spdlog の portfile）。
if(PORT STREQUAL "spdlog")
    set(SPDLOG_WCHAR_FILENAMES ON)
endif()
