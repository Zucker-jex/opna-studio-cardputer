@echo off
windres icon.rc -O coff -o icon.o
g++ -std=c++17 -O2 -mwindows main.cpp midi_file.cpp icon.o -o opna_studio_host_cpp.exe -static -static-libgcc -static-libstdc++ -lgdi32 -luser32 -lwinmm -lcomdlg32
if errorlevel 1 pause
