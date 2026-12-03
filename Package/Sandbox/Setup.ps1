$ErrorActionPreference = 'Stop'

$appModelUnlock = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock'
New-Item -Path $appModelUnlock -Force | Out-Null
New-ItemProperty -Path $appModelUnlock -Name 'AllowAllTrustedApps' -PropertyType DWord -Value 1 -Force | Out-Null
New-ItemProperty -Path $appModelUnlock -Name 'AllowDevelopmentWithoutDevLicense' -PropertyType DWord -Value 1 -Force | Out-Null

$appData = [Environment]::GetFolderPath([Environment+SpecialFolder]::ApplicationData)
if (-not $appData) {
	throw 'The roaming application data directory is unavailable.'
}
$settingsDirectory = Join-Path $appData 'AutoAwake'
New-Item -Path $settingsDirectory -ItemType Directory -Force | Out-Null
$settings = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'settings.ini') -Raw
[IO.File]::WriteAllText((Join-Path $settingsDirectory 'settings.ini'), $settings, [Text.Encoding]::Unicode)

& powershell.exe -NoProfile -ExecutionPolicy Bypass -File 'C:\AutoAwakePackage\Add-AppDevPackage.ps1' -Force -SkipLoggingTelemetry
if ($LASTEXITCODE -ne 0) {
	throw "Package installation failed with exit code $LASTEXITCODE."
}
if (-not (Get-AppxPackage -Name 'kobachi.AutoAwake')) {
	throw 'The installer completed, but AutoAwake is not installed for the current user.'
}
Write-Host 'Developer Mode is enabled and AutoAwake is installed.'
