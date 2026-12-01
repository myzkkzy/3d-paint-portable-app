# shaders: GLSL → SPIR-V（#26。architecture.md 4.3）
#   .spv は実行ファイルの隣の shaders/ に置き、配布物にも同じ配置で入れる。.spv はコミットしない
include(P3dShaders)

# 実行ファイルの出力先（qt_standard_project_setup が CMAKE_RUNTIME_OUTPUT_DIRECTORY を設定する）
if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(P3D_SHADER_OUTPUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders")
else()
    set(P3D_SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders")
endif()
set(P3D_SHADER_OUTPUT_DIR "${P3D_SHADER_OUTPUT_DIR}" PARENT_SCOPE) # テストが使う

p3d_add_shaders(p3d_shaders
    OUTPUT_DIR "${P3D_SHADER_OUTPUT_DIR}"
    INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/include"
    SOURCES
        triangle.vert
        triangle.frag
)
# インクルードファイルは IDE で見えるようにするだけ（依存は depfile で追跡する）
target_sources(p3d_shaders PRIVATE include/color.glsl)

get_target_property(_p3d_shader_outputs p3d_shaders P3D_SHADER_OUTPUTS)
install(FILES ${_p3d_shader_outputs} DESTINATION shaders)
