cmake_minimum_required(VERSION 4.2)
project(pvr.tvschedulerpro LANGUAGES CXX)
if(NOT CMAKE_GENERATOR STREQUAL "Visual Studio 18 2026" OR
   NOT CMAKE_VS_PLATFORM_TOOLSET STREQUAL "v145" OR
   NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64" OR NOT MSVC)
  message(FATAL_ERROR "Use Visual Studio 2026 with MSVC v145 and -A x64")
endif()
message(STATUS "TVSP PVR: ${CMAKE_GENERATOR}, ${CMAKE_VS_PLATFORM_TOOLSET}, ${CMAKE_VS_PLATFORM_NAME}, MSVC ${CMAKE_CXX_COMPILER_VERSION}")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(pvr.tvschedulerpro SHARED src/Client.cpp)
target_compile_features(pvr.tvschedulerpro PRIVATE cxx_std_17)
target_include_directories(pvr.tvschedulerpro PRIVATE "${KODI_INCLUDE}" "${JSON_INCLUDE}")
target_compile_definitions(pvr.tvschedulerpro PRIVATE BUILD_KODI_ADDON TARGET_WINDOWS TARGET_WINDOWS_DESKTOP WIN32_LEAN_AND_MEAN NOMINMAX
  ADDON_GLOBAL_VERSION_GENERAL_USED ADDON_GLOBAL_VERSION_GUI_USED
  ADDON_GLOBAL_VERSION_FILESYSTEM_USED ADDON_GLOBAL_VERSION_NETWORK_USED
  ADDON_GLOBAL_VERSION_TOOLS_USED ADDON_INSTANCE_VERSION_PVR_USED)
if(KODI_MAJOR STREQUAL "22")
  target_compile_definitions(pvr.tvschedulerpro PRIVATE TVSP_KODI22)
endif()
target_compile_options(pvr.tvschedulerpro PRIVATE /W3 /WX /utf-8)
target_link_libraries(pvr.tvschedulerpro PRIVATE winhttp)

add_executable(ram-ring-test tests/RamRing.cpp)
target_compile_features(ram-ring-test PRIVATE cxx_std_17)
target_compile_options(ram-ring-test PRIVATE /W3 /WX /utf-8)

add_executable(timer-window-test tests/TimerWindow.cpp)
target_compile_features(timer-window-test PRIVATE cxx_std_17)
target_compile_options(timer-window-test PRIVATE /W3 /WX /utf-8)

add_executable(transport-test tests/Transport.cpp)
target_compile_features(transport-test PRIVATE cxx_std_17)
target_compile_definitions(transport-test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(transport-test PRIVATE "${JSON_INCLUDE}")
target_compile_options(transport-test PRIVATE /W3 /WX /utf-8)
target_link_libraries(transport-test PRIVATE winhttp)
