@echo off
rem Needs MinGW gcc + windres on PATH.
rem Parrot1990.exe = v1.23 voice bank (data\1990), Parrot1991.exe = v1.26 voice bank (data\1991)
cd /d "%~dp0"
windres parrot1990.rc -O coff -o parrot1990_res.o || exit /b 1
gcc -O2 -Wall -mwindows -static parrot.c parrot1990_res.o -lwinmm -o Parrot1990.exe || exit /b 1
windres parrot1991.rc -O coff -o parrot1991_res.o || exit /b 1
gcc -O2 -Wall -mwindows -static -DPARROT_VER=\"1.26\" parrot.c parrot1991_res.o -lwinmm -o Parrot1991.exe || exit /b 1
del parrot1990_res.o parrot1991_res.o
echo Built Parrot1990.exe and Parrot1991.exe
