<#
.SYNOPSIS
Starts Windows Sandbox with the AutoAwake test package installed.
.DESCRIPTION
Create a signed sideloading package with Visual Studio first. By default, the
Package_<manifest version>_Test folder under AppPackages is used. Windows
Sandbox must be enabled on the host. The generated configuration is saved in
%TEMP% and can be deleted after the Sandbox has closed. The package and setup
script folders are shared read-only; the test certificate is trusted only in
the disposable Sandbox. Sandbox setup also installs screenshot-only sample
settings, including two application paths that do not exist.
.EXAMPLE
powershell.exe -ExecutionPolicy Bypass -File .\Package\Start-Sandbox.ps1
.EXAMPLE
powershell.exe -ExecutionPolicy Bypass -File .\Package\Start-Sandbox.ps1 -PackageDirectory 'C:\Packages\Package_Test'
#>
[CmdletBinding()]
param(
	[string]$PackageDirectory
)

$ErrorActionPreference = 'Stop'

if (-not $PackageDirectory) {
	[xml]$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Package.appxmanifest') -Raw
	$version = $manifest.Package.Identity.Version
	$PackageDirectory = Join-Path $PSScriptRoot "AppPackages\Package_${version}_Test"
}

$packageFolder = (Resolve-Path -LiteralPath $PackageDirectory).ProviderPath
if (-not (Test-Path -LiteralPath $packageFolder -PathType Container)) {
	throw "Package directory not found: $packageFolder"
}
if (-not (Test-Path -LiteralPath (Join-Path $packageFolder 'Add-AppDevPackage.ps1') -PathType Leaf)) {
	throw "Add-AppDevPackage.ps1 not found in $packageFolder. Create a signed sideloading package with test artifacts first."
}
$packages = @(Get-ChildItem -LiteralPath $packageFolder -File | Where-Object { $_.Extension -in '.msixbundle', '.appxbundle', '.msix', '.appx' })
if ($packages.Count -ne 1) {
	throw "Expected exactly one package or bundle in $packageFolder; found $($packages.Count)."
}

$setupFolder = Join-Path $PSScriptRoot 'Sandbox'
$sandboxExecutable = Join-Path $env:SystemRoot 'System32\WindowsSandbox.exe'
if (-not (Test-Path -LiteralPath $sandboxExecutable -PathType Leaf)) {
	throw 'Windows Sandbox is not available. Enable the Windows Sandbox feature first.'
}

$packageFolderXml = [System.Security.SecurityElement]::Escape($packageFolder)
$setupFolderXml = [System.Security.SecurityElement]::Escape($setupFolder)
$config = @"
<Configuration>
  <MappedFolders>
	<MappedFolder>
	  <HostFolder>$packageFolderXml</HostFolder>
	  <SandboxFolder>C:\AutoAwakePackage</SandboxFolder>
	  <ReadOnly>true</ReadOnly>
	</MappedFolder>
	<MappedFolder>
	  <HostFolder>$setupFolderXml</HostFolder>
	  <SandboxFolder>C:\AutoAwakeSandbox</SandboxFolder>
	  <ReadOnly>true</ReadOnly>
	</MappedFolder>
  </MappedFolders>
  <LogonCommand>
	<Command>powershell.exe -NoExit -ExecutionPolicy Bypass -File C:\AutoAwakeSandbox\Setup.ps1</Command>
  </LogonCommand>
</Configuration>
"@
$configPath = Join-Path $env:TEMP ("AutoAwake-Sandbox-{0}.wsb" -f [guid]::NewGuid())
[System.IO.File]::WriteAllText($configPath, $config, [System.Text.Encoding]::UTF8)
Start-Process -FilePath $sandboxExecutable -ArgumentList ('"{0}"' -f $configPath) -ErrorAction Stop
Write-Host "Windows Sandbox started. Delete $configPath after closing the Sandbox."
