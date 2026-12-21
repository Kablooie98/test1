# Automated end-to-end verification script for C64-MD + Windows 11 Markdown Server
$ErrorActionPreference = "Stop"

$ini = Get-Content "D:\Dev\C64\c64\vice.ini" -Raw
$ini = $ini -replace "MonitorServer=0", "MonitorServer=1"
$ini = $ini -replace "InitialWarpMode=0", "InitialWarpMode=1"
$ini = $ini -replace 'RsDevice3="127.0.0.1:25232"', 'RsDevice3="127.0.0.1:25233"'
Set-Content -Path "D:\Dev\C64\build\test_vice.ini" -Value $ini -Encoding ASCII
Remove-Item "D:\Dev\C64\build\screen.png" -ErrorAction SilentlyContinue
Remove-Item "D:\Dev\C64\build\srv_test.log" -ErrorAction SilentlyContinue

# 1. Start the Windows 11 TCP Markdown Server on 127.0.0.1:25233
$srv = Start-Process powershell.exe -ArgumentList "-ExecutionPolicy", "Bypass", "-File", "D:\Dev\C64\server\md_server.ps1", "-Port", "25233" -PassThru -WindowStyle Hidden -RedirectStandardOutput "D:\Dev\C64\build\srv_test.log"
Start-Sleep -Milliseconds 600

# 2. Launch VICE x64sc
$vice = Start-Process -FilePath "D:\Dev\C64\GTK3VICE-3.9-win64\bin\x64sc.exe" -ArgumentList "-config", "D:\Dev\C64\build\test_vice.ini", "D:\Dev\C64\build\c64md.prg" -PassThru

try {
    # Wait 3.5 seconds for VICE to boot, inject PRG, run C64-MD, ping server, and download all 28 lines of welcome.md!
    Start-Sleep -Milliseconds 3500

    # Connect to monitor, inject F5 (0x87) into KERNAL keyboard buffer ($0277..$0280, count at $00C6)
    $tcp2 = New-Object System.Net.Sockets.TcpClient("127.0.0.1", 6510)
    $stream2 = $tcp2.GetStream()
    $writer2 = New-Object System.IO.StreamWriter($stream2)
    $writer2.AutoFlush = $true
    $writer2.WriteLine('keybuf "\x87"')
    Start-Sleep -Milliseconds 100
    $writer2.WriteLine('x')
    $tcp2.Close()

    Start-Sleep -Milliseconds 2500

    $tcp3 = New-Object System.Net.Sockets.TcpClient("127.0.0.1", 6510)
    $stream3 = $tcp3.GetStream()
    $writer3 = New-Object System.IO.StreamWriter($stream3)
    $writer3.AutoFlush = $true
    $writer3.WriteLine('screenshot "D:/Dev/C64/build/screen.png" 2')
    Start-Sleep -Milliseconds 800
    $writer3.WriteLine('quit')
    $tcp3.Close()
    Start-Sleep -Milliseconds 800
} finally {
    if (-not $vice.HasExited) { Stop-Process -Id $vice.Id -Force -ErrorAction SilentlyContinue }
    if (-not $srv.HasExited)  { Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue }
}

Write-Host "=== SERVER LOG ===" -ForegroundColor Cyan
Get-Content "D:\Dev\C64\build\srv_test.log" -ErrorAction SilentlyContinue
Write-Host "=== SCREENSHOT ===" -ForegroundColor Cyan
Get-Item "D:\Dev\C64\build\screen.png" -ErrorAction SilentlyContinue | Select-Object FullName, Length
