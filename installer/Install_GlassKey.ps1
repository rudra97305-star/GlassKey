param(
    [string]$SourceDir = $PSScriptRoot
)

$ErrorActionPreference = "Stop"

# Version comes from the VERSION file next to (or above) this script, which the
# release archive always ships. No hardcoded number: a missing file shows as
# "unknown" in the banner rather than a stale version that looks correct.
$version = "unknown"
$versionFile = Join-Path (Join-Path $SourceDir "..") "VERSION"
if (Test-Path $versionFile) {
    $version = (Get-Content $versionFile -Raw).Trim()
} elseif (Test-Path (Join-Path $SourceDir "VERSION")) {
    $version = (Get-Content (Join-Path $SourceDir "VERSION") -Raw).Trim()
}

$vstSource = Join-Path $SourceDir "GlassKey.vst3"
if (-not (Test-Path $vstSource)) {
    $repoVst = Join-Path $SourceDir "..\build\GlassKey_artefacts\Release\VST3\GlassKey.vst3"
    if (Test-Path $repoVst) {
        $vstSource = (Resolve-Path $repoVst).Path
    } else {
        Write-Host "ERROR: Could not find GlassKey.vst3 in '$SourceDir'." -ForegroundColor Red
        exit 1
    }
}

$exeSource = Join-Path $SourceDir "GlassKey.exe"
if (-not (Test-Path $exeSource)) {
    $repoExe = Join-Path $SourceDir "..\build\GlassKey_artefacts\Release\Standalone\GlassKey.exe"
    if (Test-Path $repoExe) {
        $exeSource = (Resolve-Path $repoExe).Path
    } else {
        $exeSource = $null
    }
}

$vstTargetDir = "C:\Program Files\Common Files\VST3"
$vstTarget = Join-Path $vstTargetDir "GlassKey.vst3"

function Test-DirectoryWritable([string]$Path) {
    try {
        if (-not (Test-Path $Path)) {
            New-Item -ItemType Directory -Force -Path $Path | Out-Null
        }
        $probe = Join-Path $Path ".glasskey_install_test"
        [IO.File]::WriteAllText($probe, "ok")
        Remove-Item $probe -Force
        return $true
    } catch {
        return $false
    }
}

if (-not (Test-DirectoryWritable $vstTargetDir)) {
    Write-Host "Requesting Administrator permission to install into '$vstTargetDir'..." -ForegroundColor Yellow
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -SourceDir `"$SourceDir`""
    $proc = Start-Process -FilePath "powershell.exe" -ArgumentList $argList -Verb RunAs -Wait -PassThru
    exit $proc.ExitCode
}

Write-Host ""
Write-Host "=================================================" -ForegroundColor Green
Write-Host "  GlassKey v$version Installer - by Rudra Balpande" -ForegroundColor Green
Write-Host "=================================================" -ForegroundColor Green
Write-Host ""

if (Test-Path $vstTarget) {
    Remove-Item -Recurse -Force $vstTarget
}
Copy-Item -Recurse -Force $vstSource $vstTarget
Write-Host "[OK] Installed VST3 -> $vstTarget" -ForegroundColor Cyan

if ($exeSource -and (Test-Path $exeSource)) {
    $appDir = Join-Path $env:LOCALAPPDATA "Programs\GlassKey"
    New-Item -ItemType Directory -Force -Path $appDir | Out-Null
    $appExe = Join-Path $appDir "GlassKey.exe"
    Copy-Item -Force $exeSource $appExe
    Write-Host "[OK] Installed Standalone -> $appExe" -ForegroundColor Cyan

    try {
        $startMenuDir = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
        $lnkPath = Join-Path $startMenuDir "GlassKey.lnk"
        $wsh = New-Object -ComObject WScript.Shell
        $sc = $wsh.CreateShortcut($lnkPath)
        $sc.TargetPath = $appExe
        $sc.WorkingDirectory = $appDir
        $sc.Description = "GlassKey - Browser Key & BPM Analyzer by Rudra Balpande"
        $sc.Save()
        Write-Host "[OK] Created Start Menu shortcut -> $lnkPath" -ForegroundColor Cyan
    } catch {
        Write-Host "[INFO] Skipped Start Menu shortcut ($($_.Exception.Message))" -ForegroundColor DarkGray
    }
}

Write-Host ""
Write-Host "Next steps in FL Studio:" -ForegroundColor White
Write-Host "  1. Open FL Studio -> Options -> Manage plugins"
Write-Host "  2. Click 'Find installed plugins'"
Write-Host "  3. Add 'GlassKey' to your Master or any Mixer track"
Write-Host "  4. Play audio in your browser and click 'Detect (12s)'"
Write-Host ""
