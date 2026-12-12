# 启动 NEVO Qt 客户端模板（免安装 Qt 环境配置）
# 用法： .\client-qt\run.ps1            静态模式（默认，空闲 0% CPU）
#        .\client-qt\run.ps1 -Anim      开启动效（呼吸点/律动条）
#        .\client-qt\run.ps1 -Light     浅色模式（Apple 浅色系统色）
#        .\client-qt\run.ps1 -Members 0 隐藏成员栏（窄窗布局）
#        .\client-qt\run.ps1 -Settings  启动即展开设置面板
#        .\client-qt\run.ps1 -NoGlass   关闭侧栏毛玻璃
param(
    [switch]$Anim,
    [switch]$Light,
    [switch]$Settings,
    [switch]$NoGlass,
    [int]$Members = 1,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Rest
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$candidates = @(
    (Join-Path $here '..\build-vs18\bin\Release\nevo-client-qt.exe'),
    (Join-Path $here '..\build-qt\Release\nevo-client-qt.exe')
)
$exe = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $exe) {
    throw "未找到 nevo-client-qt.exe`n请先构建： cmake -S client-qt -B build-qt -G `"Visual Studio 18 2026`" -A x64 -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 ; cmake --build build-qt --config Release"
}

$qtBin = 'C:\Qt\6.8.3\msvc2022_64\bin'
if (Test-Path $qtBin) { $env:PATH = "$qtBin;$env:PATH" }

$argv = @()
if ($Anim) { $argv += '--anim' }
if ($Light) { $argv += '--light' }
if ($Settings) { $argv += '--settings' }
if ($NoGlass) { $argv += '--no-glass' }
$argv += @('--members', $Members)
if ($Rest) { $argv += $Rest }

Write-Host ("启动 {0} {1}" -f $exe, ($argv -join ' ')) -ForegroundColor DarkGray
Start-Process -FilePath $exe -ArgumentList $argv -WorkingDirectory (Split-Path $exe)
