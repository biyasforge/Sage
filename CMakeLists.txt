cmake_minimum_required(VERSION 3.25)

project(
	Sage
	VERSION 1.3.0
	LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

# ---------------------------------------------------------------------------
# whisper.cpp (speech recognition), built as static libraries linked into Sage.dll.
# Added before the CommonLib compile flags below so it keeps its own defaults.
# ---------------------------------------------------------------------------
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(WHISPER_SDL2 OFF CACHE BOOL "" FORCE)
set(WHISPER_CURL OFF CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)        # no vcomp140.dll dependency
# Build for AVX2 (every Intel/AMD CPU since about 2013), NOT for the CPU of the PC that builds Sage:
# GGML_NATIVE would also use AVX-VNNI or AVX-512 when the build PC has them, and voice input would then
# crash with "illegal instruction" on players' older CPUs.
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_AVX ON CACHE BOOL "" FORCE)
set(GGML_AVX2 ON CACHE BOOL "" FORCE)
set(GGML_FMA ON CACHE BOOL "" FORCE)
set(GGML_F16C ON CACHE BOOL "" FORCE)
set(GGML_AVX_VNNI OFF CACHE BOOL "" FORCE)
set(GGML_AVX512 OFF CACHE BOOL "" FORCE)
set(GGML_BACKEND_DL OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/whisper.cpp EXCLUDE_FROM_ALL)

# Same flags CommonLib's own MSVC preset uses, minus /W4 /WX (warnings are not errors here).
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/permissive->
                    $<$<COMPILE_LANGUAGE:CXX>:/Zc:preprocessor>
                    $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
                    /MP /bigobj /utf-8 /W3)

# CommonLibSSE-NG (alandtse/CommonLibVR, ng branch): SE + AE + VR, built from source.
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_PATCH_SAFETY OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibVR EXCLUDE_FROM_ALL)

if(NOT COMMAND add_commonlibsse_plugin)
	include("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibVR/cmake/CommonLibSSE.cmake")
endif()

find_package(nlohmann_json CONFIG REQUIRED)
find_path(SIMPLEINI_INCLUDE_DIR "SimpleIni.h" REQUIRED)

file(GLOB SAGE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB SAGE_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

add_commonlibsse_plugin(
	${PROJECT_NAME}
	NAME "Sage"
	AUTHOR "BiyasForge"
	VERSION ${PROJECT_VERSION}
	SOURCES ${SAGE_SOURCES} ${SAGE_HEADERS}
)

target_include_directories(
	${PROJECT_NAME}
	PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/src"
		"${CMAKE_CURRENT_SOURCE_DIR}/include"
		"${SIMPLEINI_INCLUDE_DIR}"
)

target_link_libraries(
	${PROJECT_NAME}
	PRIVATE
		nlohmann_json::nlohmann_json
		whisper
		ws2_32       # local tool server
		winmm        # microphone
		winhttp      # "Any AI" engine (HTTPS to the chosen provider)
		crypt32      # API key encryption (DPAPI)
		sapi         # Windows text-to-speech
		ole32
		oleaut32
		windowscodecs  # screenshot JPEG encoding
		shell32      # open the personas / models folders
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/pch.h)
