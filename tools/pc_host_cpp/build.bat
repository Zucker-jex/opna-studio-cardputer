@echo off
windres icon.rc -O coff -o icon.o
gcc -O2 -c ..\..\components\opna_core\src\opna.c -o opna.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_fm.c -o opna_fm.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_ssg.c -o opna_ssg.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_drum.c -o opna_drum.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\studio\patches.c -o patches.o -I..\..\components\studio
g++ -std=c++17 -O2 -mwindows main.cpp midi_file.cpp local_synth.cpp -I..\..\components\opna_core\include -I..\..\components\studio opna.o opna_fm.o opna_ssg.o opna_drum.o patches.o icon.o -o opna_studio_host_cpp.exe -static -static-libgcc -static-libstdc++ -lgdi32 -luser32 -lwinmm -lcomdlg32
if errorlevel 1 pause
