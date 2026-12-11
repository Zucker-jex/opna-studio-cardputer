@echo off
g++ -std=c++17 -O2 -mwindows main.cpp midi_file.cpp -o opna_studio_host_cpp.exe -static -static-libgcc -static-libstdc++ -lgdi32 -luser32 -lwinmm -lcomdlg32
if errorlevel 1 pause
