param([switch]$Mcp)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$env:TEMP = Join-Path $projectRoot 'local\tmp'
$env:TMP = $env:TEMP
$env:PYTHONPYCACHEPREFIX = Join-Path $projectRoot 'local\pycache'
New-Item -ItemType Directory -Path $env:TEMP -Force | Out-Null
if ($Mcp) {
    & py -3.14 (Join-Path $projectRoot 'mcp\server.py')
    exit $LASTEXITCODE
}
$appPath = Join-Path $projectRoot 'build-fast\dist\OffsetMaker\OffsetMaker.exe'
if (-not (Test-Path -LiteralPath $appPath)) { throw 'Build Offset Maker with cmake --build --preset custom-fast first.' }
# The editor is the interactive window explicitly requested by the user.
Start-Process -FilePath $appPath -ArgumentList @('--project', ('"{0}"' -f $projectRoot)) -WorkingDirectory $projectRoot
