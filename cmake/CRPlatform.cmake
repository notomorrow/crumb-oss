include_guard(GLOBAL)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# A static library's compiles don't wait for the libraries it links, only executables do.
set(CMAKE_OPTIMIZE_DEPENDENCIES ON)

# MSBuild otherwise compiles one file at a time inside each project. The multi-tool task runs a project's compiles in
# parallel, and the process count is shared across projects so the machine isn't oversubscribed.
if(CMAKE_GENERATOR MATCHES "^Visual Studio")
	set(CMAKE_VS_GLOBALS "UseMultiToolTask=true" "EnforceProcessCountAcrossBuilds=true")
endif()

if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
	if(MSVC_VERSION LESS 1950)
		message(FATAL_ERROR "Crumb needs MSVC from Visual Studio 2026 (19.50 or later), found ${CMAKE_CXX_COMPILER_VERSION}. "
			"Run from a Visual Studio 2026 developer shell.")
	endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19)
		message(FATAL_ERROR "Crumb needs Clang 19 or later, found ${CMAKE_CXX_COMPILER_VERSION}")
	endif()
else()
	message(FATAL_ERROR "Crumb builds with MSVC or Clang, found ${CMAKE_CXX_COMPILER_ID}")
endif()

if(MSVC)
	string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

	set(_cr_optimized "/O2 /Ob2")
	set(_cr_optimized_link "/DEBUG /PDBPAGESIZE:16384 /INCREMENTAL:NO /OPT:REF /OPT:ICF")
	set(CMAKE_CXX_FLAGS_DEBUG "/Od /Ob0 /RTC1")
	set(CMAKE_CXX_FLAGS_DEVELOPMENT "${_cr_optimized}")
	set(CMAKE_CXX_FLAGS_SHIPPING "${_cr_optimized} /DNDEBUG")
	set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG /PDBPAGESIZE:16384 /INCREMENTAL")
	set(CMAKE_EXE_LINKER_FLAGS_DEVELOPMENT "/DEBUG /PDBPAGESIZE:16384 /INCREMENTAL")
	set(CMAKE_EXE_LINKER_FLAGS_SHIPPING "${_cr_optimized_link}")

	add_compile_options(
		/utf-8
		/permissive-
		/Zc:__cplusplus
		/Zc:preprocessor
		/Zc:inline
		/EHs-c-
	)
	add_compile_definitions(_HAS_EXCEPTIONS=0 NOMINMAX WIN32_LEAN_AND_MEAN)
else()
	set(CMAKE_CXX_FLAGS_DEBUG "-O0 -g")
	set(CMAKE_CXX_FLAGS_DEVELOPMENT "-O2 -g")
	set(CMAKE_CXX_FLAGS_SHIPPING "-O2 -g -DNDEBUG")

	add_compile_options(-fno-exceptions)
endif()

if(APPLE AND CMAKE_OSX_ARCHITECTURES)
	set(_cr_arch "${CMAKE_OSX_ARCHITECTURES}")
else()
	set(_cr_arch "${CMAKE_SYSTEM_PROCESSOR}")
endif()
string(TOLOWER "${_cr_arch}" _cr_arch)
if(_cr_arch MATCHES "^(x86_64|amd64|x64)$")
	if(MSVC)
		add_compile_options(/arch:AVX2)
	else()
		add_compile_options(-march=x86-64-v3)
	endif()
elseif(NOT _cr_arch MATCHES "^(arm64|aarch64)$")
	message(FATAL_ERROR "Crumb builds for x86-64 with AVX2 or for ARM64, found '${_cr_arch}'")
endif()
unset(_cr_arch)

foreach(_cr_config IN ITEMS DEBUG DEVELOPMENT SHIPPING)
	set(CMAKE_C_FLAGS_${_cr_config} "${CMAKE_CXX_FLAGS_${_cr_config}}")
endforeach()
unset(_cr_config)
unset(_cr_optimized)
unset(_cr_optimized_link)

add_compile_definitions(
	CR_BUILD_DEBUG=$<CONFIG:Debug>
	CR_BUILD_DEVELOPMENT=$<CONFIG:Development>
	CR_BUILD_SHIPPING=$<CONFIG:Shipping>
	CR_ASSERTS=$<CONFIG:Debug,Development>
	CR_PLATFORM_WINDOWS=$<PLATFORM_ID:Windows>
	CR_PLATFORM_LINUX=$<PLATFORM_ID:Linux>
	CR_PLATFORM_MACOS=$<PLATFORM_ID:Darwin>
)

set(CR_SANITIZE "" CACHE STRING "Clang sanitizers to build with, such as address;undefined")
if(CR_SANITIZE)
	if(MSVC)
		message(FATAL_ERROR "CR_SANITIZE is only supported with Clang on Linux and macOS")
	endif()
	list(JOIN CR_SANITIZE "," _cr_sanitizers)
	add_compile_options(-fsanitize=${_cr_sanitizers} -fno-omit-frame-pointer -fno-sanitize-recover=all)
	add_link_options(-fsanitize=${_cr_sanitizers})
	unset(_cr_sanitizers)
endif()
