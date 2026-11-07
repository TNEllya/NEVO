# Build the NEVO portable client launcher (NEVO.exe) with the .NET Framework C# compiler.
# The launcher starts NEVO-runtime.exe and retries with sandbox/GPU flags when the
# Electron browser process crashes during Chromium startup.
param(
    [string]$Source = "$PSScriptRoot\..\webclient\launcher\NevoLauncher.cs",
    [string]$Icon = "$PSScriptRoot\..\webclient\electron\app-icon.ico",
    [string]$Out = "$PSScriptRoot\..\build\NEVO-launcher.exe"
)

$ErrorActionPreference = 'Stop'

$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path $csc)) {
    $csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
}
if (-not (Test-Path $csc)) {
    throw 'C# compiler (csc.exe) not found; install .NET Framework 4.x.'
}

New-Item -ItemType Directory -Force -Path (Split-Path $Out) | Out-Null

$args = @(
    '/nologo',
    '/target:winexe',
    '/platform:anycpu',
    '/optimize+',
    '/r:System.Windows.Forms.dll',
    "/out:$Out"
)
if (Test-Path $Icon) { $args += "/win32icon:$Icon" }
$args += $Source

& $csc @args
if ($LASTEXITCODE -ne 0) { throw "csc failed with exit code $LASTEXITCODE" }

Write-Host "Built $Out"
