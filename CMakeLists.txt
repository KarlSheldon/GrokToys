cmake_minimum_required(VERSION 3.20)
project(GrokToysAiAAA LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The processor, the chips and the bus call each other for every instruction; optimizing them
# together makes the emulator about half as fast again.
include(CheckIPOSupported)
check_ipo_supported(RESULT A500_LTO OUTPUT A500_LTO_OUTPUT LANGUAGES CXX)
if(A500_LTO)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

add_library(a500core
  src/cpu/m68k.cpp
  src/cpu/m68k_ext64.cpp
  src/cpu/m68k_jit.cpp
  src/cpu/m68k_mmu64.cpp
  src/hw/cia.cpp
  src/hw/chipset.cpp
  src/hw/aaa.cpp
  src/hw/floppy.cpp
  src/hw/gvp.cpp
  src/hw/pc286.cpp
  src/hw/a3000_hw.cpp
  src/hw/bsdsocket.cpp
  src/hw/pegasos2.cpp
  src/hw/rpi_direct.cpp
  src/hw/sam460.cpp
  src/sys/machine.cpp
  src/sys/pcmcia.cpp
  src/host/png.cpp
  src/host/print_spool.cpp
  src/host/video_out.cpp
  src/host/disk_image.cpp
  src/host/rom_file.cpp
  src/host/gzip.cpp
  src/host/disk_file.cpp
  src/host/hdz_image.cpp
  src/host/aaa_patch.cpp
  src/host/aaa_boing_demo.cpp
  src/host/nyx_paint.cpp
  src/host/pc_share.cpp
  src/host/aaa_disk_patch.cpp
  src/host/disk_tools_patch.cpp
  src/host/ffs_volume.cpp
)
target_include_directories(a500core PUBLIC include)
if(MSVC)
  target_compile_options(a500core PRIVATE /W3 /utf-8)
  target_compile_definitions(a500core PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(a500core PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function)
endif()

if(WIN32)
  target_link_libraries(a500core PUBLIC ws2_32 winhttp iphlpapi winmm)
endif()

add_executable(a500cpu tests/test_cpu.cpp)
target_link_libraries(a500cpu PRIVATE a500core)

# The 64-bit instructions, checked against the compiler's 128-bit integers, which MSVC lacks.
if(NOT MSVC)
  add_executable(ext64_tests tests/test_ext64.cpp)
  target_link_libraries(ext64_tests PRIVATE a500core)
  add_test(NAME ext64 COMMAND ext64_tests)
endif()
add_executable(jit_tests tests/test_m68k_jit.cpp)
target_link_libraries(jit_tests PRIVATE a500core)
add_test(NAME jit COMMAND jit_tests)
add_executable(disk_tests tests/test_disk.cpp)
target_link_libraries(disk_tests PRIVATE a500core)
add_test(NAME disk COMMAND disk_tests)

add_executable(a500sys tests/test_system.cpp)
target_link_libraries(a500sys PRIVATE a500core)

add_executable(a500run src/tools/a500run.cpp)
target_link_libraries(a500run PRIVATE a500core)

add_executable(a500video tests/test_video.cpp src/frontend/video_d3d11.cpp)
target_link_libraries(a500video PRIVATE a500core d3d11 d3dcompiler dxgi user32 gdi32)

add_executable(aaa_tests tests/test_aaa.cpp)
target_link_libraries(aaa_tests PRIVATE a500core)

add_executable(share_tests tests/test_share.cpp)
target_link_libraries(share_tests PRIVATE a500core)

if(WIN32)
  add_executable(AiAAA WIN32
    src/frontend/video_d3d11.cpp
    src/frontend/win32_main.cpp
  )
  target_link_libraries(AiAAA PRIVATE a500core comdlg32 user32 gdi32 shell32 comctl32 ole32 xinput d3d11 d3dcompiler dxgi winmm)
  target_compile_definitions(AiAAA PRIVATE UNICODE _UNICODE)
  if(MSVC)
    target_compile_options(AiAAA PRIVATE /utf-8)
    target_link_options(AiAAA PRIVATE /STACK:16777216)
  endif()
endif()

if(MSVC)
  target_link_options(a500cpu PRIVATE /STACK:16777216)
  target_link_options(a500sys PRIVATE /STACK:16777216)
  target_link_options(a500video PRIVATE /STACK:16777216)
  target_link_options(aaa_tests PRIVATE /STACK:16777216)
  target_link_options(a500run PRIVATE /STACK:16777216)
endif()

enable_testing()
add_test(NAME cpu COMMAND a500cpu WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME video COMMAND a500video WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME share COMMAND share_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME aaa COMMAND aaa_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
