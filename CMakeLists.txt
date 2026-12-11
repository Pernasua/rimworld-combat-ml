cmake_minimum_required(VERSION 3.25)
project(rimworld_combat_sim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(RWSIM_WERROR "Treat compiler warnings as errors" ON)

# Float results must follow C# float32 arithmetic: no fused multiply-add and no
# fast-math reassociation anywhere in the simulator (docs/adr/0001).
add_compile_options(-ffp-contract=off -fno-fast-math -Wall -Wextra -Wno-unused-parameter)
if(RWSIM_WERROR)
  add_compile_options(-Werror)
endif()

enable_testing()

# Areas in layering order. Each area lives in sim/<area>/ with include/, src/,
# tests/ and optional apps/. All sources form one library (docs/adr/0003).
set(RWSIM_AREAS core data world health stats sight combat ai game scenario env tools)

set(RWSIM_SOURCES)
set(RWSIM_INCLUDE_DIRS)
foreach(area IN LISTS RWSIM_AREAS)
  set(dir ${CMAKE_CURRENT_SOURCE_DIR}/sim/${area})
  if(IS_DIRECTORY ${dir}/include)
    list(APPEND RWSIM_INCLUDE_DIRS ${dir}/include)
  endif()
  file(GLOB_RECURSE area_sources CONFIGURE_DEPENDS ${dir}/src/*.cpp)
  list(APPEND RWSIM_SOURCES ${area_sources})
endforeach()

add_library(rwsim STATIC ${RWSIM_SOURCES})
target_include_directories(rwsim PUBLIC ${RWSIM_INCLUDE_DIRS})
# The library also goes into the shared C ABI below.
set_target_properties(rwsim PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(rwsim_test_main STATIC sim/core/test_support/test_main.cpp)
target_link_libraries(rwsim_test_main PUBLIC rwsim)
target_compile_definitions(rwsim_test_main PUBLIC RWSIM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

foreach(area IN LISTS RWSIM_AREAS)
  file(GLOB_RECURSE area_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sim/${area}/tests/*.cpp)
  if(area_tests)
    add_executable(rwsim_${area}_tests ${area_tests})
    target_link_libraries(rwsim_${area}_tests PRIVATE rwsim_test_main)
    add_test(NAME ${area} COMMAND rwsim_${area}_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  endif()
endforeach()

# The C ABI (sim/env/capi): the env as the shared library librwsim_c for the
# Python package (python/rwsim) and other hosts. The env tests compile the
# same sources to compare it with the C++ Env in one program.
file(GLOB RWSIM_CAPI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sim/env/capi/*.cpp)
add_library(rwsim_c SHARED ${RWSIM_CAPI_SOURCES})
target_link_libraries(rwsim_c PRIVATE rwsim)
target_include_directories(rwsim_c PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/sim/env/capi)
target_compile_definitions(rwsim_c PRIVATE RWSIM_C_BUILD)
set_target_properties(rwsim_c PROPERTIES OUTPUT_NAME rwsim_c)
# Export only the rwsim_ functions, through the linker rather than
# -fvisibility=hidden: hidden visibility on some objects and not others splits
# a class's type_info, and dynamic_cast and catch compare type_info.
if(APPLE)
  target_link_options(rwsim_c PRIVATE "LINKER:-exported_symbol,_rwsim_*")
elseif(UNIX)
  target_link_options(rwsim_c PRIVATE "LINKER:--exclude-libs,ALL")
endif()
target_sources(rwsim_env_tests PRIVATE ${RWSIM_CAPI_SOURCES})
target_include_directories(rwsim_env_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/sim/env/capi)

# Programs: sim/<area>/apps/<name>.cpp builds an executable called <name>.
foreach(area IN LISTS RWSIM_AREAS)
  file(GLOB area_apps CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sim/${area}/apps/*.cpp)
  foreach(app IN LISTS area_apps)
    get_filename_component(app_name ${app} NAME_WE)
    add_executable(${app_name} ${app})
    target_link_libraries(${app_name} PRIVATE rwsim)
    target_compile_definitions(${app_name} PRIVATE RWSIM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                                                   RWSIM_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  endforeach()
endforeach()
