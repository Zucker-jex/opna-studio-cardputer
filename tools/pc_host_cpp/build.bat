@echo off
windres icon.rc -O coff -o icon.o
gcc -O2 -c ..\..\components\opna_core\src\opna.c -o opna.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_fm.c -o opna_fm.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_ssg.c -o opna_ssg.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\opna_core\src\opna_drum.c -o opna_drum.o -I..\..\components\opna_core\include
gcc -O2 -c ..\..\components\studio\patches.c -o patches.o -I..\..\components\studio
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\opna\opna_timer.c -o pmd_timer.o -I..\..\components\pmd_core\include -I..\..\components\opna_core\include
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\driver\pmd_load.c -o pmd_load.o -I..\..\components\pmd_core\include -I..\..\components\opna_core\include
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\driver\player.c -o pmd_player.o -I..\..\components\pmd_core\include -I..\..\components\pmd_core\src\driver\vendor -I..\..\components\pmd_core\src\driver\vendor\fmdriver -I..\..\components\opna_core\include
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\driver\vendor\fmdriver\fmdriver_common.c -o pmd_common.o -I..\..\components\pmd_core\include -I..\..\components\pmd_core\src\driver\vendor -I..\..\components\pmd_core\src\driver\vendor\fmdriver -I..\..\components\opna_core\include
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\driver\vendor\fmdriver\fmdriver_pmd.c -o pmd_fmdriver.o -I..\..\components\pmd_core\include -I..\..\components\pmd_core\src\driver\vendor -I..\..\components\pmd_core\src\driver\vendor\fmdriver -I..\..\components\opna_core\include
gcc -O2 -std=gnu11 -c ..\..\components\pmd_core\src\driver\vendor\fmdriver\ppz8.c -o pmd_ppz8.o -I..\..\components\pmd_core\include -I..\..\components\pmd_core\src\driver\vendor -I..\..\components\pmd_core\src\driver\vendor\fmdriver -I..\..\components\opna_core\include
g++ -std=c++17 -O2 -mwindows main.cpp midi_file.cpp local_synth.cpp board_link.cpp opna.o opna_fm.o opna_ssg.o opna_drum.o patches.o pmd_timer.o pmd_load.o pmd_player.o pmd_common.o pmd_fmdriver.o pmd_ppz8.o icon.o -o opna_studio_host_cpp.exe -I..\..\components\opna_core\include -I..\..\components\studio -I..\..\components\pmd_core\include -static -static-libgcc -static-libstdc++ -lgdi32 -luser32 -lwinmm -lcomdlg32
if errorlevel 1 pause
