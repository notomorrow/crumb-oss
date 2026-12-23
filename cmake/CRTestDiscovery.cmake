include_guard(GLOBAL)

set(CR_DOCTEST_ADD_TESTS_SCRIPT "${doctest_DIR}/doctestAddTests.cmake")
if(NOT EXISTS "${CR_DOCTEST_ADD_TESTS_SCRIPT}")
	message(FATAL_ERROR "doctest's doctestAddTests.cmake wasn't found beside its package at ${doctest_DIR}")
endif()

# Registers each doctest test case in target with CTest as PREFIX<test case>, with PROPERTIES on each. The cases are
# listed when ctest runs rather than after every link, so a build never runs the test executables. The list is made
# again whenever the executable is newer than the last list.
function(cr_discover_tests target)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "PREFIX" "PROPERTIES")

	set(base "${CMAKE_CURRENT_BINARY_DIR}/${target}")
	set(script "${CR_DOCTEST_ADD_TESTS_SCRIPT}")
	set(properties "")
	foreach(property IN LISTS arg_PROPERTIES)
		string(APPEND properties " [==[${property}]==]")
	endforeach()

	file(GENERATE
		OUTPUT "${base}_discover-$<CONFIG>.cmake"
		CONTENT "set(_cr_executable [==[$<TARGET_FILE:${target}>]==])
set(_cr_tests_file [==[${base}_tests-$<CONFIG>.cmake]==])
if(EXISTS \"\${_cr_executable}\")
	if(NOT EXISTS \"\${_cr_tests_file}\" OR \"\${_cr_executable}\" IS_NEWER_THAN \"\${_cr_tests_file}\")
		set(TEST_TARGET [==[${target}]==])
		set(TEST_EXECUTABLE \"\${_cr_executable}\")
		set(TEST_EXECUTOR \"\")
		set(TEST_WORKING_DIR [==[${CMAKE_CURRENT_BINARY_DIR}]==])
		set(TEST_SPEC \"\")
		set(TEST_EXTRA_ARGS \"\")
		set(TEST_PROPERTIES${properties})
		set(TEST_ADD_LABELS \"\")
		set(TEST_PREFIX [==[${arg_PREFIX}]==])
		set(TEST_SUFFIX \"\")
		set(TEST_LIST [==[${target}_TESTS]==])
		set(TEST_JUNIT_OUTPUT_DIR \"\")
		set(CTEST_FILE \"\${_cr_tests_file}\")
		include([==[${script}]==])
	endif()
	include(\"\${_cr_tests_file}\")
else()
	add_test([==[${target}_NOT_BUILT]==] [==[${target}_NOT_BUILT]==])
endif()
")

	get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
	if(multi_config)
		set(fallback "add_test([==[${target}_NO_CONFIGURATION]==] [==[${target}_NO_CONFIGURATION]==])")
	else()
		set(fallback "include([==[${base}_discover-${CMAKE_BUILD_TYPE}.cmake]==])")
	endif()

	set(include_file "${base}_include.cmake")
	file(WRITE "${include_file}"
		"if(CTEST_CONFIGURATION_TYPE)\n"
		"\tinclude(\"${base}_discover-\${CTEST_CONFIGURATION_TYPE}.cmake\")\n"
		"else()\n"
		"\t${fallback}\n"
		"endif()\n")
	set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${include_file}")
endfunction()
