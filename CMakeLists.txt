cmake_minimum_required(VERSION 3.18)
project(gpu_checkup VERSION 0.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(GPUCHECK_WITH_CUDA "Build the CUDA backend (needs the CUDA Toolkit)" ON)

# Everything except main.cpp and the CUDA backend: shared by the app and the tests.
add_library(gpucheck_core STATIC
  src/backend_common.cpp
  src/backend_sim.cpp
  src/checks.cpp
  src/checks_common.cpp
  src/checks_device.cpp
  src/checks_heat.cpp
  src/checks_perf.cpp
  src/checks_vram.cpp
  src/common.cpp
  src/compare.cpp
  src/eventlog.cpp
  src/gpu_db.cpp
  src/json.cpp
  src/options.cpp
  src/platform.cpp
  src/report.cpp
  src/telemetry.cpp
  src/telemetry_nvml.cpp
  src/nvapi_thermal.cpp
  src/telemetry_sim.cpp)
target_include_directories(gpucheck_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(gpucheck_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
  target_compile_definitions(gpucheck_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(gpucheck_core PUBLIC wevtapi shell32)
endif()
if(MSVC)
  target_compile_options(gpucheck_core PRIVATE /W3 /utf-8)
else()
  target_compile_options(gpucheck_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

set(GPUCHECK_HAVE_CUDA OFF)
if(GPUCHECK_WITH_CUDA)
  include(CheckLanguage)
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
      if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
        set(CMAKE_CUDA_ARCHITECTURES native)
      else()
        set(CMAKE_CUDA_ARCHITECTURES 75 86)
      endif()
    endif()
    enable_language(CUDA)
    set(GPUCHECK_HAVE_CUDA ON)
  else()
    message(WARNING "CUDA Toolkit not found: building the simulator-only version (--simulate).")
  endif()
endif()

if(GPUCHECK_HAVE_CUDA)
  target_compile_definitions(gpucheck_core PUBLIC GPUCHECK_HAVE_CUDA=1)
  add_executable(gpu-checkup src/main.cpp src/backend_cuda.cu)
  set_target_properties(gpu-checkup PROPERTIES CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED ON)
else()
  add_executable(gpu-checkup src/main.cpp)
endif()
target_link_libraries(gpu-checkup PRIVATE gpucheck_core)

enable_testing()
add_executable(gpucheck_tests tests/test_core.cpp)
target_link_libraries(gpucheck_tests PRIVATE gpucheck_core)
target_compile_definitions(gpucheck_tests PRIVATE GPUCHECK_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME core COMMAND gpucheck_tests)
