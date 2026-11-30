# core: Qt にも Vulkan にも依存しないドメイン層
add_library(p3d_core STATIC
    StrokeSample.h
    Version.h
    Version.cpp
)
add_library(p3d::core ALIAS p3d_core)

target_include_directories(p3d_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(p3d_core
    PUBLIC glm::glm
    PRIVATE p3d_compile_options)
target_compile_definitions(p3d_core PRIVATE
    P3D_VERSION_STRING="${P3D_VERSION_FULL}")
