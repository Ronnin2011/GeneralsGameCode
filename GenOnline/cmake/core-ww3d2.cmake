# The sound render object needs WWAudio, which only legacy media builds.
if(NOT RTS_NEEDS_LEGACY_MEDIA)
    list(REMOVE_ITEM WW3D2_SRC soundrobj.cpp soundrobj.h)
endif()

# Without D3DX the D3DX matrix functions come from D3DXMathBgfx.cpp.
if(NOT GGC_HAS_D3DX)
    list(APPEND WW3D2_SRC D3DXMathBgfx.cpp)
endif()

# Only a build with the D3D8 runtime compiles the D3D8 backend.
if(NOT GGC_HAS_D3D8)
    list(REMOVE_ITEM WW3D2_SRC Backend/DX8Backend.cpp)
endif()

# Every backend except dx8 translates the fixed function state through these API neutral sources.
# Ronin @build 28/12/2026 DX12: d3d12 keeps the D3D9 state mirror, so it needs none of them
if(NOT GGC_RENDER_BACKEND STREQUAL "dx8" AND NOT GGC_RENDER_BACKEND STREQUAL "d3d12")
    list(APPEND WW3D2_SRC
        FixedFunctionState.cpp
        FixedFunctionState.h
        Backend/FixedFunctionTranslation.h
        Backend/FixedFunctionTranslation.cpp
    )
endif()

if(GGC_HAS_BGFX)
    include(${CMAKE_CURRENT_LIST_DIR}/core-ww3d2-bgfx.cmake)
endif()

# Ronin @build 28/12/2026 DX12: the Direct3D 12 renderer
if(GGC_HAS_D3D12)
    list(APPEND WW3D2_SRC
        Backend/R3DBackend12.cpp
        Backend/R3DBackend12.h
        Backend/R3DCalls12.cpp
        Backend/R3DCalls12.h
        Backend/R3DCopy12.h
        Backend/R3DDevice12.cpp
        Backend/R3DDevice12.h
        Backend/R3DDraw12.cpp
        Backend/R3DDraw12.h
        Backend/R3DFixed12.h
        Backend/R3DPresent12.h
        Backend/R3DResource12.cpp
        Backend/R3DResource12.h
    )
endif()

# A multi build forwards each Renderer call to the backend picked at startup.
if(GGC_RENDER_MULTI_BACKEND)
    list(APPEND WW3D2_SRC
        Backend/RendererDispatch.cpp
        RenderBackend.h
        RenderBackendFriends.h
        RendererMethods.inl
    )
endif()

# The D3D9Ex render backend translates the D3D8 calls of DX8Wrapper. VC6 builds stay on D3D8.
# Ronin @feature 02/12/2026 DX9: not in the DX9 fork - DX8Wrapper speaks Direct3D 9Ex itself; borderless is its own (dx8wrapper.cpp).
#if(NOT IS_VS6_BUILD)
#    include(${CMAKE_CURRENT_LIST_DIR}/genonline-d3d8to9.cmake)
#    # corei_ww3d2 is declared after this file is included, so the link waits for the end of the directory.
#    cmake_language(DEFER CALL target_link_libraries corei_ww3d2 INTERFACE genonline_d3d8to9)
#endif()

# The Linux font renderer reads system fonts through FreeType and Fontconfig. A browser has no system fonts.
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    find_package(Freetype REQUIRED)
    find_package(Fontconfig REQUIRED)
    cmake_language(DEFER CALL target_link_libraries corei_ww3d2 INTERFACE Freetype::Freetype Fontconfig::Fontconfig)
endif()

# The web font renderer loads the embedded UI fonts through the FreeType port of Emscripten.
if(EMSCRIPTEN)
    cmake_language(DEFER CALL target_compile_options corei_ww3d2 INTERFACE -sUSE_FREETYPE=1)
    cmake_language(DEFER CALL target_link_options corei_ww3d2 INTERFACE -sUSE_FREETYPE=1)
endif()

# The sorting pool batches its depth sorted triangles when GENONLINE_PARTICLE_BATCH is set.
list(APPEND WW3D2_SRC GenOnlineSortedBatch.cpp GenOnlineSortedBatch.h)
