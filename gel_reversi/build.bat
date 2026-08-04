@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set "GCCBIN=C:\Users\blueb\AppData\Local\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin"
set "PATH=%GCCBIN%;%PATH%"

if not exist "third_party\raylib\src\raylib.h" (
  echo Raylib missing. Run: git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git third_party/raylib
  exit /b 1
)

if not exist build mkdir build

echo === Building raylib static ===
pushd third_party\raylib\src
mingw32-make PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC CC=gcc -j%NUMBER_OF_PROCESSORS%
if errorlevel 1 (
  popd
  exit /b 1
)
popd
copy /Y third_party\raylib\src\libraylib.a build\libraylib.a >nul

echo === Building gel_reversi ===
gcc -O2 -std=c99 -Wall -Wextra -DPLATFORM_DESKTOP -Ithird_party/raylib/src -Isrc -c src/main.c -o build/main.o
if errorlevel 1 exit /b 1
gcc -O2 -std=c99 -Wall -Wextra -DPLATFORM_DESKTOP -Ithird_party/raylib/src -Isrc -c src/game.c -o build/game.o
if errorlevel 1 exit /b 1
gcc -o build/gel_reversi.exe build/main.o build/game.o -Lbuild -lraylib -lopengl32 -lgdi32 -lwinmm
if errorlevel 1 exit /b 1

for %%A in (build\gel_reversi.exe) do (
  echo ==== EXE SIZE ====
  echo %%~zA bytes
  echo Path: %%~fA
)

endlocal
