cmake_minimum_required(VERSION 3.25)
project(tiler VERSION 0.2.0 LANGUAGES CXX)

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

# The list of layers and the viewer page are part of the program.
set(_embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp")
set(_layers "${CMAKE_CURRENT_SOURCE_DIR}/layers.json")
set(_viewer "${CMAKE_CURRENT_SOURCE_DIR}/viewer/index.html")
add_custom_command(OUTPUT "${_embedded}"
  COMMAND ${CMAKE_COMMAND} "-DOUT=${_embedded}" "-DFILES=layers_json=${_layers}|viewer_html=${_viewer}" -P "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
  DEPENDS "${_layers}" "${_viewer}" embed.cmake VERBATIM)

add_library(tiler_core STATIC
  "${_embedded}" src/layers.cpp src/stage.cpp
  src/geo.cpp src/rtin.cpp src/gltf.cpp src/workspace.cpp
  src/terrain.cpp src/horizon.cpp src/around.cpp src/buildings.cpp src/building_profiles.cpp src/building_details.cpp src/trees.cpp src/crops.cpp src/water.cpp
    src/roads.cpp src/models.cpp src/furniture.cpp src/street_lighting.cpp src/power.cpp src/power_layout.cpp src/airport.cpp src/landmarks.cpp src/district.cpp src/query.cpp src/assemble.cpp src/mask.cpp src/world.cpp
    src/materials.cpp src/objmesh.cpp src/lights.cpp src/masts.cpp src/structures.cpp src/tunnels.cpp src/helipads.cpp src/waterworks.cpp src/waterside.cpp src/industry.cpp src/industry_models.cpp src/grounds.cpp src/sports_models.cpp src/site_models.cpp src/plant_models.cpp src/countryside.cpp src/places.cpp src/ships.cpp src/ship_models.cpp src/rail.cpp src/barriers.cpp src/fences.cpp src/plots.cpp src/pools.cpp src/greenhouses.cpp src/energy.cpp src/ktx2.cpp src/tracks.cpp src/lettering.cpp src/stations.cpp src/motorway.cpp)

# The version of the Blender generator's packages that district.cpp reads.
set(_contract "${CMAKE_CURRENT_SOURCE_DIR}/../contract/generator.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_contract}")
file(READ "${_contract}" _contract_json)
string(JSON _district_contract GET "${_contract_json}" district)
set_source_files_properties(src/district.cpp PROPERTIES COMPILE_DEFINITIONS "TILER_DISTRICT_CONTRACT=${_district_contract}")

target_include_directories(tiler_core PUBLIC src ${EARCUT_HPP_INCLUDE_DIRS})
target_compile_definitions(tiler_core PUBLIC TILER_VERSION="${PROJECT_VERSION}")
target_link_libraries(tiler_core PUBLIC GDAL::GDAL nlohmann_json::nlohmann_json meshoptimizer::meshoptimizer KTX::ktx)

add_executable(tiler src/main.cpp)
target_link_libraries(tiler PRIVATE tiler_core CLI11::CLI11)

# Runtime data next to the executable so the binary works without environment variables.
# (With the libraries of a Linux distribution, preset "linux", GDAL and PROJ find their own data.)
set(_vcpkg_share "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")
if(EXISTS "${_vcpkg_share}/proj")
add_custom_command(TARGET tiler POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${_vcpkg_share}/proj" "$<TARGET_FILE_DIR:tiler>/proj"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${_vcpkg_share}/gdal" "$<TARGET_FILE_DIR:tiler>/gdal-data"
  VERBATIM)
endif()

option(TILER_TESTS "Build unit tests" ON)
if(TILER_TESTS)
  enable_testing()
  find_package(GTest CONFIG REQUIRED)
  add_executable(tiler-tests tests/test_files.cpp tests/test_stage.cpp tests/test_geo.cpp tests/test_rtin.cpp tests/test_gltf.cpp tests/test_mask.cpp tests/test_airport.cpp tests/test_lights.cpp tests/test_landmarks.cpp tests/test_buildings.cpp tests/test_power.cpp tests/test_objects.cpp tests/test_waterworks.cpp tests/test_countryside.cpp tests/test_places.cpp tests/test_industry.cpp tests/test_ships.cpp tests/test_plots.cpp tests/test_workspace.cpp tests/test_district.cpp tests/test_query.cpp tests/test_crops.cpp tests/test_transport.cpp tests/test_landing_tunnels.cpp tests/test_grounds.cpp
    tests/test_vectors.cpp tests/test_waterside.cpp)
  target_link_libraries(tiler-tests PRIVATE tiler_core GTest::gtest GTest::gtest_main)
  target_compile_definitions(tiler-tests PRIVATE ATLAS_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../tools/atlas/tests" ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../assets" CONTRACT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../contract" TILER_EXE="$<TARGET_FILE:tiler>")
  add_dependencies(tiler-tests tiler)
  include(GoogleTest)
  if(EXISTS "${_vcpkg_share}/proj")   # (the tiler sets this itself, the tests do not go through its main)
    gtest_discover_tests(tiler-tests DISCOVERY_MODE PRE_TEST PROPERTIES ENVIRONMENT "PROJ_DATA=${_vcpkg_share}/proj")
  else()
    gtest_discover_tests(tiler-tests DISCOVERY_MODE PRE_TEST)
  endif()
endif()
