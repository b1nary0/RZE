@rem RZE's git hooks (Tools/git-hooks: the version check before a push), in this clone's own config. Only at the top
@rem of a git checkout (not a source copy inside another repository) and not on CI. A core.hooksPath set to another
@rem folder is left alone, with a warning.
@setlocal
@set "ROOT=%~dp0.."
@if not defined GITHUB_ACTIONS call :GitHooks
"../Tools/Sharpmake/Sharpmake.Application.exe" "/sources('RZE.sharpmake.cs')"
@exit /b %ERRORLEVEL%

:GitHooks
@where git >nul 2>&1 || exit /b 0
@git -C "%ROOT%" rev-parse --show-cdup >nul 2>&1 || exit /b 0
@set "CDUP="
@for /f "delims=" %%c in ('git -C "%ROOT%" rev-parse --show-cdup') do @set "CDUP=%%c"
@if defined CDUP exit /b 0
@set "HOOKS="
@for /f "delims=" %%h in ('git -C "%ROOT%" config --get core.hooksPath') do @set "HOOKS=%%h"
@if not defined HOOKS (
    git -C "%ROOT%" config core.hooksPath Tools/git-hooks
    echo Git hooks: on ^(core.hooksPath = Tools/git-hooks^)
    exit /b 0
)
@if not "%HOOKS%"=="Tools/git-hooks" echo Git hooks: core.hooksPath is "%HOOKS%", so RZE's ^(Tools/git-hooks^) are off. Set it to Tools/git-hooks to turn them on. 1>&2
@exit /b 0
