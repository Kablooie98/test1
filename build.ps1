param(
    [switch]$Launch,
    [switch]$StartServer,
    [switch]$Cols64,
    [switch]$Cols80
)

$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$CC65 = "$Root\tools\cc65\bin\cl65.exe"
$C1541 = "$Root\GTK3VICE-3.9-win64\bin\c1541.exe"
$X64SC = "$Root\GTK3VICE-3.9-win64\bin\x64sc.exe"
$CSC   = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"

New-Item -ItemType Directory -Path "$Root\build" -Force | Out-Null

$ModeLabel = if ($Cols80) { "80-Column Hi-Res Bitmap Mode" } elseif ($Cols64) { "64-Column Hi-Res Mode" } else { "40-Column Hardware Text Mode (Default)" }
Write-Host "[1/3] Compiling C64-MD with cc65 ($ModeLabel)..." -ForegroundColor Cyan

$CC65Args = @(
    "-t", "c64", "-O", "-Oi", "-Or", "-Cl",
    "-C", "$Root\c64\c64md.cfg",
    "-m", "$Root\build\c64md.map",
    "-o", "$Root\build\c64md.prg"
)
if ($Cols80) {
    $CC65Args += "-DDEFAULT_COLS_80=1"
} elseif ($Cols64) {
    $CC65Args += "-DDEFAULT_COLS_64=1"
}
$CC65Args += @(
    "$Root\c64\src\main.c",
    "$Root\c64\src\editor.c",
    "$Root\c64\src\font.c",
    "$Root\c64\src\reu.c",
    "$Root\c64\src\net_acia.c",
    "$Root\c64\src\disk.c",
    "$Root\c64\src\bmp64_asm.s",
    "$Root\c64\src\bmp80_asm.s"
)
& $CC65 @CC65Args

if ($LASTEXITCODE -ne 0) {
    throw "Compilation failed!"
}

Write-Host "[2/3] Packaging build\c64md.d64 disk image..." -ForegroundColor Cyan
& $C1541 -format "c64md,01" d64 "$Root\build\c64md.d64" `
    -attach "$Root\build\c64md.d64" `
    -write "$Root\build\c64md.prg" c64md | Out-Null

Write-Host "[3/3] Compiling Windows 11 Markdown TCP Server (MdServer.exe)..." -ForegroundColor Cyan
$existingSrv = Get-Process -Name "MdServer*" -ErrorAction SilentlyContinue
if ($existingSrv) {
    Stop-Process -Id $existingSrv.Id -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 200
}
& $CSC /nologo /optimize+ /out:"$Root\build\MdServer.exe" "$Root\server\MdServer.cs"
if ($LASTEXITCODE -ne 0) {
    throw "MdServer.cs compilation failed!"
}

Write-Host "Build succeeded! -> $Root\build\c64md.d64 & $Root\build\MdServer.exe" -ForegroundColor Green
if (Test-Path "$Root\c64\c64md_sym.vkm") {
    Copy-Item "$Root\c64\c64md_sym.vkm" "$Root\GTK3VICE-3.9-win64\C64\gtk3_sym.vkm" -Force
}

if ($StartServer) {
    $existingVice = Get-Process -Name "x64sc*" -ErrorAction SilentlyContinue
    if ($existingVice) {
        Stop-Process -Id $existingVice.Id -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 300
    }
    $existing = Get-NetTCPConnection -LocalPort 25232 -ErrorAction SilentlyContinue
    if ($existing) {
        foreach ($conn in $existing) {
            if ($conn.OwningProcess -gt 4) {
                Stop-Process -Id $conn.OwningProcess -Force -ErrorAction SilentlyContinue
            }
        }
        Start-Sleep -Milliseconds 300
    }
    Write-Host "Starting Windows 11 Markdown Server (MdServer.exe) on 127.0.0.1:25232..." -ForegroundColor Green
    Start-Process -FilePath "$Root\build\MdServer.exe"
    Start-Sleep -Milliseconds 500
}

if ($Launch) {
    $RoamingVice = "$env:APPDATA\vice"
    if (Test-Path "$Root\c64\vice.ini") {
        New-Item -ItemType Directory -Path $RoamingVice -Force | Out-Null
        Copy-Item "$Root\c64\vice.ini" "$RoamingVice\vice.ini" -Force
    }
    if (Test-Path "$Root\c64\c64md_sym.vkm") {
        Copy-Item "$Root\c64\c64md_sym.vkm" "$Root\GTK3VICE-3.9-win64\C64\gtk3_sym.vkm" -Force
    }
    Write-Host "Launching VICE C64 (16MB REU + SwiftLink `$DE00 TCP 127.0.0.1:25232)..." -ForegroundColor Green
    Start-Process -FilePath $X64SC -ArgumentList @(
        "-config", "$Root\c64\vice.ini",
        "-keymap", "2",
        "-symkeymap", "$Root\c64\c64md_sym.vkm",
        "$Root\build\c64md.prg"
    )
}
