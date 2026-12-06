cmake_minimum_required(VERSION 3.25)
project(spain_tiler VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
  add_compile_options(/W3 /permissive- /utf-8 /EHsc /MP /bigobj)
  add_compile_definitions(NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
endif()

find_package(GDAL CONFIG REQUIRED)
find_package(CLI11 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_path(EARCUT_HPP_INCLUDE_DIRS "mapbox/earcut.hpp" REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(Ktx CONFIG REQUIRED)

add_library(spain_tiler_core STATIC
  src/geo.cpp src/rtin.cpp src/gltf.cpp src/workspace.cpp
  src/terrain.cpp src/buildings.cpp src/building_profiles.cpp src/building_details.cpp src/trees.cpp src/water.cpp
    src/roads.cpp src/furniture.cpp src/power.cpp src/power_layout.cpp src/airport.cpp src/landmarks.cpp src/assemble.cpp src/mask.cpp src/world.cpp
    src/materials.cpp src/objmesh.cpp src/structures.cpp src/rail.cpp src/barriers.cpp src/greenhouses.cpp src/energy.cpp src/ktx2.cpp)
target_include_directories(spain_tiler_core PUBLIC src ${EARCUT_HPP_INCLUDE_DIRS})
target_link_libraries(spain_tiler_core PUBLIC GDAL::GDAL nlohmann_json::nlohmann_json meshoptimizer::meshoptimizer KTX::ktx)

add_executable(spain-tiler src/main.cpp)
target_link_libraries(spain-tiler PRIVATE spain_tiler_core CLI11::CLI11)

# Runtime data next to the executable so the binary works without environment variables.
set(_vcpkg_share "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")
add_custom_command(TARGET spain-tiler POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${_vcpkg_share}/proj" "$<TARGET_FILE_DIR:spain-tiler>/proj"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${_vcpkg_share}/gdal" "$<TARGET_FILE_DIR:spain-tiler>/gdal-data"
  VERBATIM)

option(SPAIN_TILER_TESTS "Build unit tests" ON)
if(SPAIN_TILER_TESTS)
  enable_testing()
  find_package(GTest CONFIG REQUIRED)
  add_executable(spain-tiler-tests tests/test_geo.cpp tests/test_rtin.cpp tests/test_gltf.cpp tests/test_mask.cpp tests/test_airport.cpp tests/test_landmarks.cpp tests/test_buildings.cpp tests/test_power.cpp tests/test_objects.cpp)
  target_link_libraries(spain-tiler-tests PRIVATE spain_tiler_core GTest::gtest GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(spain-tiler-tests DISCOVERY_MODE PRE_TEST)
endif()
