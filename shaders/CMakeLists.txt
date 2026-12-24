# shaders: GLSL → SPIR-V（#26。architecture.md 4.3）
#   .spv は実行ファイルの隣の shaders/ に置き、配布物にも同じ配置で入れる。.spv はコミットしない
include(Ppa3dShaders)

# 実行ファイルの出力先（qt_standard_project_setup が CMAKE_RUNTIME_OUTPUT_DIRECTORY を設定する）
if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(PPA3D_SHADER_OUTPUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders")
else()
    set(PPA3D_SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders")
endif()
set(PPA3D_SHADER_OUTPUT_DIR "${PPA3D_SHADER_OUTPUT_DIR}" PARENT_SCOPE) # テストが使う

ppa3d_add_shaders(
    ppa3d_shaders
    OUTPUT_DIR "${PPA3D_SHADER_OUTPUT_DIR}"
    INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/include"
    SOURCES
        triangle.vert
        triangle.frag
        mesh.vert
        mesh.frag
        composite.vert
        composite.frag
        composite_overlay.frag
        composite_normal.frag
        depth.vert
        depth.frag
        paint.vert
        paint.frag
        uv_island.vert
        uv_island.frag
        seam_offset.frag
        thumbnail.frag
        layer_merge.frag
        env_prefilter.frag
        env_irradiance.frag
        brdf_lut.frag
)
# インクルードファイルは IDE で見えるようにするだけ（依存は depfile で追跡する）
target_sources(
    ppa3d_shaders
    PRIVATE
        include/color.glsl
        include/composite_layer.glsl
        include/seam.glsl
        include/pbr.glsl
        include/environment.glsl
        include/ibl_sampling.glsl
        include/height_normal.glsl
        include/normal_blend.glsl
)

get_target_property(_ppa3d_shader_outputs ppa3d_shaders PPA3D_SHADER_OUTPUTS)
install(FILES ${_ppa3d_shader_outputs} DESTINATION shaders)
