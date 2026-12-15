# GLSL のシェーダーを glslc で SPIR-V に変換する（#26）
#
#   ppa3d_add_shaders(<target>
#       OUTPUT_DIR <dir>             # .spv を置くフォルダ（実行ファイルの隣の shaders/）
#       INCLUDE_DIRS <dir>...        # #include の検索先
#       SOURCES <file>...)           # triangle.vert など。<file>.spv を出力する
#
#   - 依存関係：glslc -MD が書く depfile を DEPFILE に渡すので、#include したファイルを
#     変えても作り直される（Ninja で有効）
#   - Debug は -g（RenderDoc でソースを見られる）、それ以外は -O
#   - PPA3D_WARNINGS_AS_ERRORS が ON なら -Werror（C++ と同じく CI だけ）
#   - 出力したファイルの一覧はターゲットのプロパティ PPA3D_SHADER_OUTPUTS に入る（install 用）

# glslc は Vulkan SDK（環境変数 VULKAN_SDK）のものを使う。
#   find_package(Vulkan COMPONENTS glslc) は glslc しか使わなくても vulkan-1.lib を必須にし、
#   CI で入れる SDK では vulkan-1.lib が見つからず失敗するため、glslc だけを直接探す
#   （vulkan-1.lib にはもともとリンクしない。CLAUDE.md「Vulkan の規約」）
if(NOT TARGET ppa3d::glslc)
    find_program(
        PPA3D_GLSLC_EXECUTABLE
        NAMES glslc
        HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin"
        DOC "glslc (Vulkan SDK)"
        REQUIRED
    )
    add_executable(ppa3d::glslc IMPORTED GLOBAL)
    set_target_properties(ppa3d::glslc PROPERTIES IMPORTED_LOCATION "${PPA3D_GLSLC_EXECUTABLE}")
    message(STATUS "glslc: ${PPA3D_GLSLC_EXECUTABLE}")
endif()

function(ppa3d_add_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "OUTPUT_DIR" "INCLUDE_DIRS;SOURCES")
    if(NOT arg_OUTPUT_DIR OR NOT arg_SOURCES)
        message(FATAL_ERROR "ppa3d_add_shaders: OUTPUT_DIR と SOURCES が必要です")
    endif()

    set(_flags --target-env=vulkan1.3 $<IF:$<CONFIG:Debug>,-g,-O>)
    if(PPA3D_WARNINGS_AS_ERRORS)
        list(APPEND _flags -Werror)
    endif()
    foreach(_dir IN LISTS arg_INCLUDE_DIRS)
        list(APPEND _flags -I "${_dir}")
    endforeach()

    set(_outputs)
    foreach(_source IN LISTS arg_SOURCES)
        get_filename_component(_source_path "${_source}" ABSOLUTE)
        get_filename_component(_name "${_source}" NAME)
        set(_output "${arg_OUTPUT_DIR}/${_name}.spv")
        set(_depfile "${CMAKE_CURRENT_BINARY_DIR}/${_name}.d")
        add_custom_command(
            OUTPUT "${_output}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${arg_OUTPUT_DIR}"
            COMMAND ppa3d::glslc ${_flags} -MD -MF "${_depfile}" -o "${_output}" "${_source_path}"
            MAIN_DEPENDENCY "${_source_path}"
            DEPFILE "${_depfile}"
            COMMENT "glslc ${_name}"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
        list(APPEND _outputs "${_output}")
    endforeach()

    add_custom_target(${target} ALL DEPENDS ${_outputs} SOURCES ${arg_SOURCES})
    set_property(TARGET ${target} PROPERTY PPA3D_SHADER_OUTPUTS "${_outputs}")
endfunction()
