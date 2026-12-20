cmake_minimum_required(VERSION 3.25)
project(dsc_chronon_frame LANGUAGES C CXX)

set(CHRONON_SOURCE "" CACHE PATH "Chronon source tree at the validated revision")
set(DSC_GENERATED "" CACHE PATH "Output from tools/generate_chronon.py")
if(NOT EXISTS "${CHRONON_SOURCE}/src/chronon/Chronon.hpp" OR NOT EXISTS "${DSC_GENERATED}/bindings.hpp")
  message(FATAL_ERROR "Set CHRONON_SOURCE and DSC_GENERATED to the prepared source and generated files")
endif()
set(CHRONON_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CHRONON_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
add_subdirectory("${CHRONON_SOURCE}" chronon EXCLUDE_FROM_ALL)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(DSC_SANITIZERS "Enable address and undefined-behavior sanitizers" OFF)
set(DSC_CANDIDATE_DIR "" CACHE PATH "Optional FM-Agent candidates indexed by module task")
set(DSC_SOURCE_DIR "" CACHE PATH "Pinned dsce_rtl_cmodel source for the slice C reference")

set(DSC_FRAME_MODEL_SOURCES
  models/controller/module.c
  models/band/c_abi_adapter.cpp
  models/band/module.c
  models/bp/c_abi_adapter.cpp
  models/bp/module.c
  models/cfg/c_abi_adapter.cpp
  models/cfg/module.c
  models/datapath/c_abi_adapter.cpp
  models/datapath/module.c
  models/entropy/c_abi_adapter.cpp
  models/entropy/module.c
  models/flat/module.c
  models/frame_output/c_abi_adapter.cpp
  models/frame_output/module.c
  models/frame_wiring/module.cpp
  models/frontend/c_abi_adapter.cpp
  models/frontend/module.c
  models/ich/c_abi_adapter.cpp
  models/ich/module.c
  models/line/c_abi_adapter.cpp
  models/line/module.c
  models/mode/c_abi_adapter.cpp
  models/mode/module.c
  models/mux/c_abi_adapter.cpp
  models/mux/module.c
  models/output/c_abi_adapter.cpp
  models/output/module.c
  models/pixels/c_abi_adapter.cpp
  models/pixels/module.c
  models/pps/module.c
  models/pqr/module.c
  models/rate/c_abi_adapter.cpp
  models/rate/module.c
  models/scheduler/c_abi_adapter.cpp
  models/scheduler/module.c
  models/slice_wiring/module.cpp
)
set(DSC_FRAME_IMPLEMENTATION)
foreach(source IN LISTS DSC_FRAME_MODEL_SOURCES)
  set(selected "${source}")
  if(DSC_CANDIDATE_DIR AND source MATCHES "^models/([^/]+)/module[.](c|cpp)$")
    set(candidate "${DSC_CANDIDATE_DIR}/${CMAKE_MATCH_1}/module.${CMAKE_MATCH_2}")
    if(EXISTS "${candidate}")
      set(selected "${candidate}")
      set_source_files_properties("${selected}" PROPERTIES INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/models/${CMAKE_MATCH_1}")
    endif()
  endif()
  list(APPEND DSC_FRAME_IMPLEMENTATION "${selected}")
endforeach()
add_executable(dsc_frame_chronon framework/full_main.cpp ${DSC_FRAME_IMPLEMENTATION})
target_include_directories(dsc_frame_chronon PRIVATE "${DSC_GENERATED}" include framework)
target_compile_definitions(dsc_frame_chronon PRIVATE
  DSC_CHRONON_CONFIG="${DSC_GENERATED}/frame.chronon.yaml")
target_link_libraries(dsc_frame_chronon PRIVATE chronon::core)
if(DSC_SANITIZERS)
  target_compile_options(dsc_frame_chronon PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(dsc_frame_chronon PRIVATE -fsanitize=address,undefined)
endif()

if(DSC_SOURCE_DIR)
  add_executable(dsc_ctrl_project_c verification/c_controller.cpp "${DSC_SOURCE_DIR}/model/slice_ctrl.c")
  target_include_directories(dsc_ctrl_project_c PRIVATE "${DSC_GENERATED}" include verification
    "${DSC_SOURCE_DIR}/model" "${DSC_SOURCE_DIR}/model/helpers")
endif()
