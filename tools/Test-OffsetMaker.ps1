# QtBin is the MSYS2 UCRT64 bin folder with Qt 6 (default: the QT_BIN environment variable).
param([string]$QtBin=$env:QT_BIN)
$ErrorActionPreference='Stop'
if(-not $QtBin){throw 'Pass -QtBin or set QT_BIN to the MSYS2 UCRT64 bin folder.'}
$projectRoot=Split-Path -Parent $PSScriptRoot
# MSYS2 keeps its shell tools in <msys root>\usr\bin, two levels above the UCRT64 bin folder.
$env:PATH="$QtBin;$([System.IO.Path]::GetFullPath((Join-Path $QtBin '..\..\usr\bin')));"+$env:PATH
$env:TEMP=Join-Path $projectRoot 'local\tmp'
$env:TMP=$env:TEMP
$buildPath=Join-Path $projectRoot 'build-tests'
New-Item -ItemType Directory -Path $buildPath -Force | Out-Null
Push-Location $buildPath
try {
    & qmake6 (Join-Path $projectRoot 'tests\PoseTests.pro') 'CONFIG+=release'
    if($LASTEXITCODE -ne 0){throw 'Test configuration failed'}
    & mingw32-make -s -j2
    if($LASTEXITCODE -ne 0){throw 'Test compilation failed'}
    & (Join-Path $buildPath 'release\OffsetMakerPoseTests.exe') $projectRoot
    if($LASTEXITCODE -ne 0){throw 'Pose tests failed'}
} finally { Pop-Location }
