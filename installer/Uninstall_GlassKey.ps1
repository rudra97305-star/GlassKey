$ErrorActionPreference = "Stop"

$vstTarget = "C:\Program Files\Common Files\VST3\GlassKey.vst3"

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if ((Test-Path $vstTarget) -and (-not (Test-IsAdmin))) {
    try {
        $probe = Join-Path $vstTarget ".uninstall_test"
        [IO.File]::WriteAllText($probe, "ok")
        Remove-Item $probe -Force
    } catch {
        $proc = Start-Process -FilePath "powershell.exe" -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`"" -Verb RunAs -Wait -PassThru
        exit $proc.ExitCode
    }
}

if (Test-Path $vstTarget) {
    Remove-Item -Recurse -Force $vstTarget
    Write-Host "[OK] Removed $vstTarget" -ForegroundColor Cyan
} else {
    Write-Host "[INFO] VST3 not found at $vstTarget" -ForegroundColor DarkGray
}

$appDir = Join-Path $env:LOCALAPPDATA "Programs\GlassKey"
if (Test-Path $appDir) {
    Remove-Item -Recurse -Force $appDir
    Write-Host "[OK] Removed $appDir" -ForegroundColor Cyan
}

$lnkPath = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\GlassKey.lnk"
if (Test-Path $lnkPath) {
    Remove-Item -Force $lnkPath
    Write-Host "[OK] Removed Start Menu shortcut" -ForegroundColor Cyan
}

Write-Host ""
Write-Host "GlassKey has been uninstalled." -ForegroundColor Green
