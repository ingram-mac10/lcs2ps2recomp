# The windowless host (LCS_HEADLESS): no SDL, Dear ImGui, Vulkan or any other download. Provides the same lcs_host target
# as src/platform + src/rhi + src/render.
add_library(lcs_headless STATIC
    host_headless.cpp
    "${CMAKE_SOURCE_DIR}/src/platform/deflate.cpp"
    "${CMAKE_SOURCE_DIR}/src/platform/png.cpp"
)
# this folder first: its imgui.h stands in for the library's
target_include_directories(lcs_headless PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(lcs_headless PUBLIC LCS_HEADLESS=1)
