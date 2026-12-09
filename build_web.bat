@echo off
rem Needs the Emscripten SDK's emcc on PATH (run emsdk_env.bat first).
rem Builds the browser version into dist\web (index.html, parrot.js, parrot.wasm), or into the folder given.
rem Both voice banks are built in; the page picks one.
cd /d "%~dp0"
set OUT=%~1
if "%OUT%"=="" set OUT=dist\web
if not exist "%OUT%" mkdir "%OUT%"
call emcc -O2 -Wall -std=gnu23 parrot.c --no-entry -sMODULARIZE -sEXPORT_ES6 -sENVIRONMENT=web ^
    -sEXPORTED_FUNCTIONS=_malloc -sEXPORTED_RUNTIME_METHODS=HEAPU8 -o "%OUT%\parrot.js" || exit /b 1
copy /y web\index.html "%OUT%" >nul || exit /b 1
echo Built %OUT%\parrot.js, parrot.wasm and index.html
