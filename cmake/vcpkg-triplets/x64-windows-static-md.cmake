# vcpkg 標準の x64-windows-static-md に、ツールセットの固定を加えたオーバーレイ triplet（#7）。
# CMakePresets.json の VCPKG_OVERLAY_TRIPLETS で読み込む。
# 依存ライブラリを静的リンクするため、アプリ本体と同じ v143 でビルドしないとリンクできない。
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_PROVIDED_FORTRAN ON)

set(VCPKG_PLATFORM_TOOLSET v143)
