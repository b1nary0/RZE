# One step of the Jenkinsfile's Windows stage, run from the job's workspace.
#   windows.ps1 <step> <configuration> <results path>
# The checkout is in src/. Results (JUnit XML, the smoke test's output, the package) go to the path given.
param([string]$Step, [string]$Config, [string]$Results)
$ErrorActionPreference = 'Stop'
Set-Location "$env:WORKSPACE/src"
switch ($Step) {
    'generate' {
        git clean -ffdxq
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        Set-Location RZE
        & ./GenerateSolutions.bat
    }
    'build' {
        $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
        $install = & $vswhere -latest -products * -property installationPath
        # Node reuse is off so no MSBuild process outlives the build, holding files or an old environment
        & "$install/MSBuild/Current/Bin/MSBuild.exe" RZE/RZE.sln /m /nodeReuse:false /nologo /v:minimal "/p:Configuration=$Config" /p:Platform=x64
    }
    'unittests' { & "./RZE/_build/$Config/UnitTests.exe" --reporters=junit "--out=$Results/unittests.xml" }
    'burn' { & "./RZE/_build/$Config/SourceAssetBurner.exe" }
    'smoke' { python .ci/scripts/editor_smoke.py --config $Config --out "$Results/smoke" }
    'package' {
        # The programs find their data in the folder above _build, so the zip keeps that layout. The .pdb files stay in,
        # for debugging a crash of this exact build; .lib and .map files aren't needed to run or debug it
        $folders = @($Config.Split(',') | ForEach-Object { "RZE/_build/$_" }) + 'RZE/Assets', 'RZE/Config', 'RZE/ProjectData', 'RZE/logo.png'
        New-Item -ItemType Directory -Force (Split-Path $Results) | Out-Null
        & "$env:SystemRoot/System32/tar.exe" -a -c -f $Results --options zip:compression-level=1 --exclude 'RZE/_build/*.lib' --exclude 'RZE/_build/*.exp' --exclude 'RZE/_build/*.map' --exclude 'RZE/_build/*.log' $folders
    }
    default { throw "Unknown step $Step" }
}
exit $LASTEXITCODE
