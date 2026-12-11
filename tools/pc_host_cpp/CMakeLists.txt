cmake_minimum_required(VERSION 3.16)
project(opna_studio_host_cpp C CXX)
enable_language(RC)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(opna_studio_host_cpp WIN32
  main.cpp midi_file.cpp local_synth.cpp
  ../../components/opna_core/src/opna.c
  ../../components/opna_core/src/opna_fm.c
  ../../components/opna_core/src/opna_ssg.c
  ../../components/opna_core/src/opna_drum.c
  ../../components/studio/patches.c
  icon.rc)
target_include_directories(opna_studio_host_cpp PRIVATE
  ../../components/opna_core/include
  ../../components/studio)
target_link_libraries(opna_studio_host_cpp PRIVATE winmm comdlg32 gdi32 user32)
if(MINGW)
  target_link_options(opna_studio_host_cpp PRIVATE -static -static-libgcc -static-libstdc++)
endif()
