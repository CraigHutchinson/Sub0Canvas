cmake_minimum_required(VERSION 3.20)
project(RouteSample LANGUAGES NONE)

include(CTest)
include(cmake/Routes.cmake)
add_route_tests("${CMAKE_CURRENT_SOURCE_DIR}")
