if(TARGET gyldan::testing)
    add_executable(table_tests table_test.cpp extended_test.cpp address_cache_test.cpp allocation_probe.cpp)
else()
    add_executable(table_tests minimal_test.cpp)
endif()
target_link_libraries(table_tests PRIVATE gyldan::object_table GTest::gtest_main)
if(MSVC)
    target_compile_options(table_tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
else()
    target_compile_options(table_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()
include(GoogleTest)
gtest_discover_tests(table_tests DISCOVERY_MODE PRE_TEST)
if(TARGET gyldan::testing)
    find_package(Threads REQUIRED)
    target_link_libraries(table_tests PRIVATE gyldan::testing Threads::Threads)
    gyldan_check_sources(SourceRules ${PROJECT_SOURCE_DIR})
    gyldan_check_headers(table_tests ${PROJECT_SOURCE_DIR})
    if(GYLDAN_OBJECT_TABLE_INSTALL)
        gyldan_check_consumers(${PROJECT_SOURCE_DIR} ${PROJECT_BINARY_DIR})
    endif()
    include(FetchContent)
    FetchContent_GetProperties(googletest)
    add_test(NAME Consumer.without-test-support COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/standalone -DCONFIG=$<CONFIG>
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}" "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DOSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}" "-DCXX_FLAGS=${CMAKE_CXX_FLAGS}"
        "-DLINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}" "-DDEPENDENCY_ROOT=${GYLDAN_DEPENDENCY_ROOT}"
        "-DGOOGLETEST_SOURCE=${googletest_SOURCE_DIR}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_standalone.cmake)
    set_tests_properties(Consumer.without-test-support PROPERTIES TIMEOUT 300)
endif()

if(GYLDAN_OBJECT_TABLE_TEST_GENERATIONS)
    if(NOT TARGET gyldan::testing)
        message(FATAL_ERROR "Extended generations integration requires test support; portable model remains standalone")
    endif()
    set(GYLDAN_GENERATIONS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GYLDAN_GENERATIONS_INSTALL OFF CACHE BOOL "" FORCE)
    require_member(gyldan::generations gyldan-generations)
    target_sources(table_tests PRIVATE generations_test.cpp)
    target_link_libraries(table_tests PRIVATE gyldan::generations)
endif()
