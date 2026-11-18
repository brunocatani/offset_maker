#Requires -Version 7.0
param(
    [Parameter(Mandatory=$true)][string]$SourceFile,
    [Parameter(Mandatory=$true)][ValidateSet('right','left')][string]$Hand
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$sourcePath=(Resolve-Path -LiteralPath $SourceFile).Path
$source=Get-Content -LiteralPath $sourcePath -Raw | ConvertFrom-Json -AsHashtable
if($source.format -ne 3 -or -not $source.ContainsKey($Hand)) { throw 'Expected a format 3 offset with the selected hand.' }
$plugin=[string]$source.object.plugin
if($plugin -notmatch '^[A-Za-z0-9_. -]+\.(esm|esp|esl)$' -or $source.object.id -notmatch '^0x[0-9A-Fa-f]{8}$') { throw 'Invalid load-order independent identity.' }
$fileName=$plugin+'_'+$source.object.id.Substring(2).ToUpperInvariant()+'.json'
$runtimeRoot=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout4VR\Mods_Config\ROCK\SavedGrabOffsets'
$destination=Join-Path $runtimeRoot $fileName
if(-not (Test-Path -LiteralPath $runtimeRoot -PathType Container)){throw 'Regular ROCK saved-offset directory does not exist.'}
$backupRoot=Join-Path $projectRoot ('exports\backups\'+(Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $backupRoot -Force | Out-Null
$originalExists=Test-Path -LiteralPath $destination
$oldHash=$null
if($originalExists){
    $oldHash=(Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash
    Copy-Item -LiteralPath $destination -Destination (Join-Path $backupRoot $fileName)
    $merged=Get-Content -LiteralPath $destination -Raw | ConvertFrom-Json -AsHashtable
    if($merged.object.plugin -ne $plugin -or $merged.object.id -ne $source.object.id){throw 'Destination identity differs.'}
}else{$merged=@{object=$source.object}}
$merged.format=3
$merged.objectName=$source.objectName
$merged[$Hand]=$source[$Hand]
$staged=Join-Path $backupRoot ('new-'+$fileName)
$merged | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath $staged -Encoding utf8NoBOM
$newHash=(Get-FileHash -LiteralPath $staged -Algorithm SHA256).Hash
# All preparation and backups stay on F:. The authorized production file alone
# is replaced in place; the opposite hand comes from the current destination.
Copy-Item -LiteralPath $staged -Destination $destination
if((Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $newHash){throw 'Production copy verification failed; restore the preserved backup.'}
$manifest=@{destination=$destination;hand=$Hand;source=$sourcePath;oldHash=$oldHash;newHash=$newHash;originalExists=$originalExists;backup=if($originalExists){Join-Path $backupRoot $fileName}else{$null};deployedAt=(Get-Date -Format o);requiresGameRestart=$true}
$manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $backupRoot 'manifest.json') -Encoding utf8NoBOM
$manifest | ConvertTo-Json -Depth 5
