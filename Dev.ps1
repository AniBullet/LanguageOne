# LanguageOne: the daily development loop on Windows.
#
#   .\Dev.ps1 link  -Project D:\Proj\Proj.uproject    link the plugin into the project's Plugins folder (no copying)
#   .\Dev.ps1 build -Project D:\Proj\Proj.uproject    compile the project's editor with the plugin
#   .\Dev.ps1 open  -Project D:\Proj\Proj.uproject    start the editor
#   .\Dev.ps1 log   -Project D:\Proj\Proj.uproject    print the plugin's lines from the last editor log
#
# -Project is remembered in .dev-project after the first use. -Engine 5.7 overrides the version in the .uproject.

param(
    [Parameter(Position = 0)][ValidateSet("link", "build", "open", "log")][string]$Command = "build",
    [string]$Project,
    [string]$Engine
)

$ErrorActionPreference = "Stop"
$PluginName = "LanguageOne"
$Root = $PSScriptRoot
$Remembered = Join-Path $Root ".dev-project"

function Stop-WithMessage([string]$Message) {
    Write-Host $Message -ForegroundColor Red
    exit 1
}

if (-not $Project -and (Test-Path $Remembered)) { $Project = (Get-Content $Remembered -Raw).Trim() }
if (-not $Project -or -not (Test-Path $Project)) { Stop-WithMessage "Pass -Project <path to .uproject> (remembered afterwards)." }
$Project = (Resolve-Path $Project).Path
Set-Content -Path $Remembered -Value $Project -Encoding UTF8
$ProjectDir = Split-Path $Project -Parent
$ProjectName = [System.IO.Path]::GetFileNameWithoutExtension($Project)

function Get-EngineDir {
    $Association = if ($Engine) { $Engine } else { (Get-Content $Project -Raw | ConvertFrom-Json).EngineAssociation }
    # Launcher installs are registered by version, source builds by GUID.
    $Dir = (Get-ItemProperty "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$Association" -ErrorAction SilentlyContinue).InstalledDirectory
    if (-not $Dir) { $Dir = (Get-ItemProperty "HKCU:\SOFTWARE\Epic Games\Unreal Engine\Builds" -ErrorAction SilentlyContinue).$Association }
    if (-not $Dir -or -not (Test-Path $Dir)) { Stop-WithMessage "Unreal Engine '$Association' not found. Pass -Engine 5.7 (an installed version)." }
    return $Dir
}

function Show-PluginLog {
    $Log = Join-Path $ProjectDir "Saved\Logs\$ProjectName.log"
    if (-not (Test-Path $Log)) { Stop-WithMessage "No log at $Log" }
    Select-String -Path $Log -Pattern "LanguageOne|Error:|Ensure condition failed" | ForEach-Object { $_.Line }
}

switch ($Command) {
    "link" {
        $Target = Join-Path $ProjectDir "Plugins\$PluginName"
        New-Item -ItemType Directory -Path (Split-Path $Target -Parent) -Force | Out-Null
        if (Test-Path $Target) { Stop-WithMessage "$Target already exists. Remove it first if it is an old copy." }
        # A junction needs no admin rights; edits in this repository are live in the project.
        New-Item -ItemType Junction -Path $Target -Target (Join-Path $Root $PluginName) | Out-Null
        Write-Host "Linked $Target -> $(Join-Path $Root $PluginName)" -ForegroundColor Green
    }
    "build" {
        $Build = Join-Path (Get-EngineDir) "Engine\Build\BatchFiles\Build.bat"
        & $Build "${ProjectName}Editor" Win64 Development "-Project=$Project" -WaitMutex
        if ($LASTEXITCODE -ne 0) { Stop-WithMessage "Build failed. The first error above is the one to fix; later ones often follow from it. (A Blueprint-only project has no editor target: add any C++ class to it once.)" }
        Write-Host "Build OK" -ForegroundColor Green
    }
    "open" {
        $Editor = Join-Path (Get-EngineDir) "Engine\Binaries\Win64\UnrealEditor.exe"
        Start-Process $Editor -ArgumentList "`"$Project`""
    }
    "log" { Show-PluginLog }
}
exit 0
