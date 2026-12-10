# LanguageOne: package one zip per engine version for Fab, plus the release pre-flight.
#
#   .\Package.ps1                      every supported engine version
#   .\Package.ps1 -Versions 5.7,5.8    only these
#
# Each zip holds one LanguageOne folder (what Fab expects) whose .uplugin carries that EngineVersion.
# Runs on Windows PowerShell 5.1 and on pwsh (Windows, macOS, Linux).

param(
    [string]$OutputDir = "Packages/Release",
    [string[]]$Versions = @("5.1", "5.2", "5.3", "5.4", "5.5", "5.6", "5.7", "5.8", "5.9")
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$PluginName = "LanguageOne"
$Root = $PSScriptRoot
$PluginDir = Join-Path $Root $PluginName
$OutputPath = if ([System.IO.Path]::IsPathRooted($OutputDir)) { $OutputDir } else { Join-Path $Root $OutputDir }

# The order is the upload order on Fab; the index in the file name stays stable when a new version is appended.
$AllVersions = @("5.1", "5.2", "5.3", "5.4", "5.5", "5.6", "5.7", "5.8", "5.9")
# powershell -File passes "5.7,5.8" as one string
$Wanted = @($Versions -split "," | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Unknown = @($Wanted | Where-Object { $AllVersions -notcontains $_ })
if ($Unknown.Count -gt 0) {
    Write-Host "Unknown engine version(s): $($Unknown -join ', '). Supported: $($AllVersions -join ', ')" -ForegroundColor Red
    exit 1
}

$Utf8NoBom = New-Object System.Text.UTF8Encoding $false
$UpluginPath = Join-Path $PluginDir "$PluginName.uplugin"
$UpluginText = [System.IO.File]::ReadAllText($UpluginPath, $Utf8NoBom)
$PluginVersion = ($UpluginText | ConvertFrom-Json).VersionName
if ($UpluginText -notmatch '(?m)^\{\s*$') {
    Write-Host "$PluginName.uplugin: expected the opening brace on a line of its own" -ForegroundColor Red
    exit 1
}

Write-Host "Packaging $PluginName v$PluginVersion" -ForegroundColor Cyan
# The release notes come from the "### vX.Y" section of each usage guide (see docs/RELEASING.md). Only check here.
Get-ChildItem (Join-Path $Root "docs") -Filter "*.md" | ForEach-Object {
    $Guide = [System.IO.File]::ReadAllText($_.FullName, $Utf8NoBom)
    if ($Guide -match "(?m)^### v\d" -and $Guide -notmatch "(?m)^### v$([regex]::Escape($PluginVersion)) ") {
        Write-Warning "$($_.Name) has no '### v$PluginVersion' section; the release workflow will refuse to publish"
    }
}

# Everything in the plugin folder ships, except build output.
$ExcludedDirs = @("Binaries", "Intermediate", "Saved", "DerivedDataCache", ".vs")
$ExcludedExtensions = @(".pdb", ".exp", ".lib", ".obj")
$Files = @(Get-ChildItem -Path $PluginDir -Recurse -File | Where-Object {
    $Relative = $_.FullName.Substring($PluginDir.Length).TrimStart('\', '/')
    $Parts = $Relative -split '[\\/]'
    -not ($Parts | Where-Object { $ExcludedDirs -contains $_ }) -and ($ExcludedExtensions -notcontains $_.Extension)
})

New-Item -ItemType Directory -Path $OutputPath -Force | Out-Null

foreach ($Version in $Wanted) {
    $Index = "{0:D2}" -f ($AllVersions.IndexOf($Version) + 1)
    $ZipName = "${Index}_${PluginName}_UE${Version}.zip"
    $ZipPath = Join-Path $OutputPath $ZipName
    if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }

    # Insert EngineVersion as text, so the rest of the file stays byte for byte what is in the repository.
    $NewLine = if ($UpluginText.Contains("`r`n")) { "`r`n" } else { "`n" }
    $Packaged = [regex]::new('(?m)^\{[ \t]*\r?$').Replace($UpluginText, "{$NewLine`t`"EngineVersion`": `"$Version.0`",", 1)

    $Zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        $HasContent = $false
        foreach ($File in $Files) {
            # Zip entries use forward slashes whatever the platform.
            $Relative = $File.FullName.Substring($PluginDir.Length).TrimStart('\', '/') -replace '\\', '/'
            if ($Relative.StartsWith("Content/")) { $HasContent = $true }
            $Entry = $Zip.CreateEntry("$PluginName/$Relative", [System.IO.Compression.CompressionLevel]::Optimal)
            $Stream = $Entry.Open()
            try {
                $Bytes = if ($Relative -eq "$PluginName.uplugin") { $Utf8NoBom.GetBytes($Packaged) } else { [System.IO.File]::ReadAllBytes($File.FullName) }
                $Stream.Write($Bytes, 0, $Bytes.Length)
            }
            finally { $Stream.Dispose() }
        }
        # Fab requires a Content directory in every code plugin, even one without content.
        if (-not $HasContent) { $null = $Zip.CreateEntry("$PluginName/Content/") }
    }
    finally { $Zip.Dispose() }

    $SizeKB = [math]::Round((Get-Item $ZipPath).Length / 1KB)
    Write-Host "  $ZipName  ($SizeKB KB)" -ForegroundColor Green
}

# Same checks the CI runs. Skipped with a warning when Python is not installed.
$Python = @("python", "python3", "py") | Where-Object { Get-Command $_ -ErrorAction SilentlyContinue } | Select-Object -First 1
if ($Python) {
    & $Python (Join-Path $Root "Tools/preflight.py") --zips $OutputPath
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
else {
    Write-Warning "Python not found: skipped Tools/preflight.py"
}

Write-Host ""
Write-Host "Zips are in $OutputPath. On Fab, upload each one to its engine version." -ForegroundColor Cyan
exit 0
