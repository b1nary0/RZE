**Setup on Windows** (Visual Studio 2026, Direct3D 11):

1) Install Visual Studio 2026 with the **Desktop development with C++** workload (the v145 toolset and Windows SDK
   10.0.26100), the .NET SDK 8 or later (for Sharpmake), and the **.NET Framework 4.8 targeting pack** (under
   Individual components, for the solution's `SharpmakeProject`). The libraries are committed under `RZE\ThirdParty`
2) Generate the solution: `cd RZE` and run `GenerateSolutions.bat` (again whenever a source file is added or
   removed). It writes `RZE.sln`, and turns on the repository's git hooks
3) Build: open `RZE.sln` and pick **Development** in Visual Studio's configuration list the first time (optimized,
   with asserts and symbols; Visual Studio remembers it). Debug is unoptimized, for stepping through code line by
   line, and Retail is the build that ships. From a Developer Command Prompt, the same build is
   `msbuild RZE.sln /m /p:Configuration=Development /p:Platform=x64`
4) Burn the assets: `_build\development\SourceAssetBurner.exe`
5) Start the Editor or the Game: `_build\development\Editor.exe` or `_build\development\Game.exe`, optionally with
   `-scene Sponza.scene`. To run one from Visual Studio, set it as the startup project

**Setup on Linux** (Fedora 45, with an OpenGL 4.5 driver):

1) Install the tools and libraries: `sudo dnf install clang lld make dotnet-sdk-10.0 SDL3-devel libshaderc-devel assimp-devel`
   (Sharpmake needs .NET 8 or later, so any `dotnet-sdk-*` package from 8.0 on works; Fedora 45 no longer packages 8.0)
2) Generate the Makefiles: `cd RZE && ./GenerateSolutions.sh` (again whenever a source file is added or removed)
3) Build: `make -j$(nproc)`, which builds Development: optimized, with asserts and symbols. `config=debug` is
   unoptimized, for stepping through code line by line, and `config=retail` is the build that ships. It compiles every
   project at once, then links; `make -f RZE.make config=development` is the same build, one project after another
   (`RZE.make` on its own defaults to Debug)
4) Burn the assets: `./_build/development/SourceAssetBurner`
5) Start the Editor or the Game: `./_build/development/Editor` or `./_build/development/Game`, optionally with
   `-scene Sponza.scene`

To work on RZE with Claude Code, follow [the workflow's setup](.claude/workflow/SETUP.md).

To build, debug and get IntelliSense in VS Code, open `Tools/Linux/VSCode/RZE.code-workspace` (see the README there).



[![Codacy Badge](https://api.codacy.com/project/badge/Grade/1e7ff76592894b2799776314e66f1f4d)](https://app.codacy.com/manual/b1nary0/RZE?utm_source=github.com&utm_medium=referral&utm_content=b1nary0/RZE&utm_campaign=Badge_Grade_Dashboard)
[![Windows](https://img.shields.io/endpoint?url=https://gist.githubusercontent.com/b1nary0/b8a91c68717285b03779812f49acc568/raw/RZE-windows.json)](https://github.com/b1nary0/RZE/commits/look-what-claude-can-do)
[![Linux](https://img.shields.io/endpoint?url=https://gist.githubusercontent.com/b1nary0/b8a91c68717285b03779812f49acc568/raw/RZE-linux.json)](https://github.com/b1nary0/RZE/commits/look-what-claude-can-do)
