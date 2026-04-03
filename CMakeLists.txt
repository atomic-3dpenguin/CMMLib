cmake_minimum_required(VERSION 3.16)

project(CMMLib
    VERSION 0.1.0
    DESCRIPTION "Static-allocation embedded command messaging headers"
    LANGUAGES CXX
)

include(CMakePackageConfigHelpers)
include(CTest)
include(FetchContent)

set(CMMLIB_CMAKE_DIR "${CMAKE_CURRENT_BINARY_DIR}/cmake")

add_library(CMMLib INTERFACE)
add_library(CMMLib::CMMLib ALIAS CMMLib)

target_compile_features(CMMLib INTERFACE cxx_std_17)

target_include_directories(CMMLib
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:include>
)

write_basic_package_version_file(
    "${CMMLIB_CMAKE_DIR}/CMMLibConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CMMLibConfig.cmake.in"
    "${CMMLIB_CMAKE_DIR}/CMMLibConfig.cmake"
    INSTALL_DESTINATION lib/cmake/CMMLib
)

install(
    TARGETS CMMLib
    EXPORT CMMLibTargets
)

export(
    EXPORT CMMLibTargets
    FILE "${CMMLIB_CMAKE_DIR}/CMMLibTargets.cmake"
    NAMESPACE CMMLib::
)

install(
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/src/cmm
    DESTINATION include
)

install(
    EXPORT CMMLibTargets
    FILE CMMLibTargets.cmake
    NAMESPACE CMMLib::
    DESTINATION lib/cmake/CMMLib
)

install(
    FILES
        "${CMMLIB_CMAKE_DIR}/CMMLibConfig.cmake"
        "${CMMLIB_CMAKE_DIR}/CMMLibConfigVersion.cmake"
    DESTINATION lib/cmake/CMMLib
)

if(BUILD_TESTING)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )

    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    add_executable(cmmlib_tests
        tests/cmm_tests.cpp
    )

    target_link_libraries(cmmlib_tests
        PRIVATE
            CMMLib::CMMLib
            GTest::gtest
            GTest::gtest_main
    )

    add_test(NAME cmmlib_tests COMMAND cmmlib_tests)
endif()
