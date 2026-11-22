# Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.21)
project(threshold_foveation VERSION 0.2.0 LANGUAGES C)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

add_library(threshold_foveation SHARED foveation.c rate_map.c profile_angular.c)
add_library(ThresholdFoveation::threshold_foveation ALIAS threshold_foveation)
target_compile_features(threshold_foveation PUBLIC c_std_11)
target_include_directories(threshold_foveation PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
set_target_properties(threshold_foveation PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION 1)
if(NOT APPLE AND NOT WIN32)
  target_link_libraries(threshold_foveation PRIVATE m)
endif()
# The portable core never needs Metal; OFF checks that on macOS too.
option(TF_ENABLE_METAL "Build the Metal adapters (macOS)" ${APPLE})
if(TF_ENABLE_METAL)
  enable_language(OBJC)
  target_sources(threshold_foveation PRIVATE metal.m)
  target_link_libraries(threshold_foveation PRIVATE "-framework Metal" "-framework Foundation")
  set_target_properties(threshold_foveation PROPERTIES INSTALL_NAME_DIR "@rpath" MACOSX_RPATH ON)
endif()

if(BUILD_TESTING)
  add_executable(test_core tests/test_core.c)
  target_link_libraries(test_core PRIVATE threshold_foveation)
  add_test(NAME source_precedence COMMAND test_core)
  add_executable(test_profiles tests/test_profiles.c)
  target_include_directories(test_profiles PRIVATE tests)
  target_link_libraries(test_profiles PRIVATE threshold_foveation)
  add_test(NAME portable_profiles COMMAND test_profiles)
  add_executable(bench_profiles tests/bench_profiles.c tests/bench_legacy.c)
  target_include_directories(bench_profiles PRIVATE tests)
  target_link_libraries(bench_profiles PRIVATE threshold_foveation)
  set(assertion_tests test_core test_profiles)
  if(NOT APPLE AND NOT WIN32)
    target_link_libraries(test_profiles PRIVATE m)
    target_link_libraries(bench_profiles PRIVATE m)
  endif()
  if(TF_ENABLE_METAL)
    add_executable(test_metal tests/test_metal.m)
    target_link_libraries(test_metal PRIVATE threshold_foveation "-framework Metal" "-framework Foundation")
    add_test(NAME metal_maps COMMAND test_metal)
    set_tests_properties(metal_maps PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(test_metal_profiles tests/test_metal_profiles.m)
    target_include_directories(test_metal_profiles PRIVATE tests)
    target_link_libraries(test_metal_profiles PRIVATE threshold_foveation "-framework Metal" "-framework Foundation")
    add_test(NAME metal_profile_equivalence COMMAND test_metal_profiles)
    set_tests_properties(metal_profile_equivalence PROPERTIES SKIP_RETURN_CODE 77)
    list(APPEND assertion_tests test_metal test_metal_profiles)
  endif()
  foreach(test_target IN LISTS assertion_tests)
    if(MSVC)
      target_compile_options(${test_target} PRIVATE /UNDEBUG)
    else()
      target_compile_options(${test_target} PRIVATE -UNDEBUG)
    endif()
  endforeach()
endif()

install(TARGETS threshold_foveation EXPORT ThresholdFoveationTargets
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/threshold_foveation.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES COPYING.LIB LICENSE.MIT NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/threshold-foveation)
install(EXPORT ThresholdFoveationTargets NAMESPACE ThresholdFoveation::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ThresholdFoveation)
configure_package_config_file(cmake/ThresholdFoveationConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/ThresholdFoveationConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ThresholdFoveation)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/ThresholdFoveationConfigVersion.cmake
  VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/ThresholdFoveationConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/ThresholdFoveationConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ThresholdFoveation)
configure_file(cmake/threshold-foveation.pc.in ${CMAKE_CURRENT_BINARY_DIR}/threshold-foveation.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/threshold-foveation.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
