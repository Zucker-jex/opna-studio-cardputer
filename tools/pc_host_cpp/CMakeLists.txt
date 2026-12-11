cmake_minimum_required(VERSION 3.16)
project(opna_studio_host_cpp C CXX)
set(CMAKE_C_STANDARD 11)
enable_language(RC)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(opna_studio_host_cpp WIN32
  main.cpp midi_file.cpp local_synth.cpp board_link.cpp
  ../../components/opna_core/src/opna.c
  ../../components/opna_core/src/opna_fm.c
  ../../components/opna_core/src/opna_ssg.c
  ../../components/opna_core/src/opna_drum.c
  ../../components/studio/patches.c
  ../../components/pmd_core/src/opna/opna_timer.c
  ../../components/pmd_core/src/driver/pmd_load.c
  ../../components/pmd_core/src/driver/player.c
  ../../components/pmd_core/src/driver/vendor/fmdriver/fmdriver_common.c
  ../../components/pmd_core/src/driver/vendor/fmdriver/fmdriver_pmd.c
  ../../components/pmd_core/src/driver/vendor/fmdriver/ppz8.c
  icon.rc)
target_include_directories(opna_studio_host_cpp PRIVATE
  ../../components/opna_core/include
  ../../components/studio
  ../../components/pmd_core/include
  ../../components/pmd_core/src/driver/vendor
  ../../components/pmd_core/src/driver/vendor/fmdriver)
target_link_libraries(opna_studio_host_cpp PRIVATE winmm comdlg32 gdi32 user32)
if(MINGW)
  target_link_options(opna_studio_host_cpp PRIVATE -static -static-libgcc -static-libstdc++)
endif()
