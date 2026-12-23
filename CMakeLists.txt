cmake_minimum_required(VERSION 3.30)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CRConfigurations)

project(Crumb LANGUAGES C CXX)

include(CRPlatform)
include(CRWarnings)
include(CRModule)
include(CRDependencies)

option(CR_BUILD_TESTS "Build the doctest executable for each module" ON)

if(CR_BUILD_TESTS)
	enable_testing()
	find_package(doctest CONFIG REQUIRED)
	include(CRTestDiscovery)
endif()

cr_add_module(Core PRIVATE_DEPS zstd::libzstd)
cr_add_module(Crumb.Common DEPS Core PRIVATE_DEPS BLAKE3::blake3 SQLite::SQLite3 MbedTLS::mbedtls)
cr_add_module(Crumb.Server DEPS Crumb.Common PRIVATE_DEPS Argon2::Argon2)
cr_add_module(Crumb.Client DEPS Crumb.Common)
cr_add_module(Crumb.Cli DEPS Crumb.Client)
cr_add_module(Crumb.Daemon DEPS Crumb.Server)

cr_finalize_modules()

add_executable(crumb Source/Launch/CrumbMain.cpp)
cr_target_link_modules(crumb Crumb.Cli)
cr_set_warnings(crumb)
set_target_properties(crumb PROPERTIES FOLDER Executables)

add_executable(crumbd Source/Launch/CrumbDaemonMain.cpp)
cr_target_link_modules(crumbd Crumb.Daemon)
cr_set_warnings(crumbd)
set_target_properties(crumbd PROPERTIES FOLDER Executables)


set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT crumb)
