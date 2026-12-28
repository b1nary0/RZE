@echo off
REM Builds the Game in Development, which the Editor's Launch Game starts (GameBuilder.cpp), as BuildGame.sh does
REM Finds MSBuild through vswhere, so this works outside a Visual Studio developer prompt
REM Builds as Visual Studio does, since the Editor shares its libraries with the Game and each records how it was built:
REM - with the 64-bit MSBuild: after the 32-bit one, Visual Studio recompiles every shared library
REM - through the solution: after the project alone, Visual Studio doesn't see them as up to date, and links again
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -find MSBuild\**\Bin\amd64\MSBuild.exe`) do set msbuildPath=%%i

if not defined msbuildPath (
	echo MSBuild not found. Install Visual Studio with the C++ workload.
	exit /b 1
)

"%msbuildPath%" "%~dp0RZE.sln" -target:Game -property:Configuration=Development -property:Platform=x64 -verbosity:minimal -nologo
