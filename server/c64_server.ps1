# PowerShell TCP Markdown Server for C64-MD (Zero external dependencies!)
param(
    [string]$MarkdownDir = "$PSScriptRoot\sample_docs",
    [int]$Port = 25232
)

$ErrorActionPreference = "Stop"
if (-not (Test-Path $MarkdownDir)) {
    New-Item -ItemType Directory -Path $MarkdownDir -Force | Out-Null
}
$MarkdownDir = (Resolve-Path $MarkdownDir).Path

function Read-ExactBytes([System.Net.Sockets.NetworkStream]$stream, [int]$count, [int]$timeoutMs = 10000) {
    $stream.ReadTimeout = $timeoutMs
    $buf = New-Object byte[] $count
    $offset = 0
    while ($offset -lt $count) {
        try {
            $read = $stream.Read($buf, $offset, $count - $offset)
            if ($read -le 0) { return $null }
            $offset += $read
        } catch {
            return $null
        }
    }
    return ,$buf
}

function Send-Byte([System.Net.Sockets.NetworkStream]$stream, [byte]$b) {
    $stream.WriteByte($b)
    $stream.Flush()
}

function Send-ByteWithAck([System.Net.Sockets.NetworkStream]$stream, [byte]$b) {
    $stream.WriteByte($b)
    $stream.Flush()
    $ack = Read-ExactBytes $stream 1 5000
    if ($null -eq $ack -or $ack[0] -ne 0x06) {
        return $false
    }
    return $true
}

function Send-BytesWithAck([System.Net.Sockets.NetworkStream]$stream, [byte[]]$bytes, [int]$count) {
    for ($i = 0; $i -lt $count; $i++) {
        if (-not (Send-ByteWithAck $stream $bytes[$i])) {
            return $false
        }
    }
    return $true
}

function Sanitize-FileName([string]$name) {
    $base = [System.IO.Path]::GetFileName($name.Trim())
    if ([string]::IsNullOrWhiteSpace($base)) { $base = "untitled.md" }
    return $base
}

function Normalize-And-SplitLines([string]$rawText) {
    # Normalize common UTF-8 punctuation to clean ASCII equivalents for the C64 font
    $clean = $rawText -replace "`r`n", "`n" -replace "`r", "`n"
    $clean = $clean.Replace([string][char]0x2022, "*").Replace([string][char]0x00B0, " deg")
    $clean = $clean.Replace([string][char]0x2014, "--").Replace([string][char]0x2013, "-")
    $clean = $clean.Replace([string][char]0x2018, "'").Replace([string][char]0x2019, "'")
    $clean = $clean.Replace([string][char]0x201C, '"').Replace([string][char]0x201D, '"')
    $clean = $clean.Replace([string][char]0x2026, "...")

    $rawLines = $clean -split "`n"
    $out = New-Object System.Collections.Generic.List[string]
    foreach ($line in $rawLines) {
        $s = $line
        while ($s.Length -gt 254) {
            # Split on last space at or before column 250 so long paragraphs never get truncated!
            $cut = $s.LastIndexOf(' ', 250)
            if ($cut -le 0) { $cut = 250 }
            $out.Add($s.Substring(0, $cut))
            $s = $s.Substring($cut).TrimStart(' ')
        }
        $out.Add($s)
        if ($out.Count -ge 2048) { break }
    }
    return ,$out
}

Write-Host "==========================================================" -ForegroundColor Green
Write-Host " C64-MD Windows 11 Markdown File Server (PowerShell TCP)" -ForegroundColor Green
Write-Host " Listening on : 127.0.0.1:$Port" -ForegroundColor Cyan
Write-Host " Shared Folder: $MarkdownDir" -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Green

$endpoint = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Loopback, $Port)
$listener = New-Object System.Net.Sockets.TcpListener($endpoint)
$listener.Start()

try {
    while ($true) {
        Write-Host "[SERVER] Waiting for VICE C64 connection on 127.0.0.1:$Port..." -ForegroundColor DarkGray
        $client = $listener.AcceptTcpClient()
        $client.NoDelay = $true
        $stream = $client.GetStream()
        Write-Host "[SERVER] VICE C64 connected from $($client.Client.RemoteEndPoint)!" -ForegroundColor Green

        try {
            while ($client.Connected) {
                # Wait for 'M' 'D' magic header (ignore any stray bytes)
                $b1 = Read-ExactBytes $stream 1 600000
                if ($null -eq $b1) { break }
                if ($b1[0] -ne 0x4D) {
                    Write-Host ("[NOISE] Ignored byte 0x{0:X2}" -f $b1[0]) -ForegroundColor DarkGray
                    continue
                } # 'M'

                $b2 = Read-ExactBytes $stream 1 2000
                if ($null -eq $b2 -or $b2[0] -ne 0x44) {
                    Write-Host ("[NOISE] Expected 'D', got 0x{0:X2}" -f ($b2[0])) -ForegroundColor DarkGray
                    continue
                } # 'D'

                $hdr = Read-ExactBytes $stream 2 2000
                if ($null -eq $hdr) { break }
                $cmd = $hdr[0]
                $nameLen = $hdr[1]

                $fileName = ""
                if ($nameLen -gt 0) {
                    $nameBytes = Read-ExactBytes $stream $nameLen 3000
                    if ($null -eq $nameBytes) { break }
                    $fileName = [System.Text.Encoding]::ASCII.GetString($nameBytes)
                }

                switch ($cmd) {
                    1 { # CMD_PING (0x01)
                        Write-Host "[PING] C64 pinged server -> replying ACK" -ForegroundColor Yellow
                        Send-Byte $stream 0x06
                    }
                    2 { # CMD_LIST (0x02)
                        $files = @(Get-ChildItem -Path $MarkdownDir -File | Where-Object { $_.Extension -in ".md", ".txt", ".markdown" } | Select-Object -First 18)
                        Write-Host "[LIST] Sending $($files.Count) Markdown filenames to C64..." -ForegroundColor Cyan
                        if (-not (Send-ByteWithAck $stream 0x06)) { continue }
                        if (-not (Send-ByteWithAck $stream ([byte]$files.Count))) { continue }

                        foreach ($f in $files) {
                            $fBytes = [System.Text.Encoding]::ASCII.GetBytes($f.Name)
                            $len = [Math]::Min(46, $fBytes.Length)
                            if (-not (Send-ByteWithAck $stream ([byte]$len))) { break }
                            if (-not (Send-BytesWithAck $stream $fBytes $len)) { break }
                        }
                        Write-Host "[LIST] Completed directory listing." -ForegroundColor Cyan
                    }
                    3 { # CMD_GET / Load File (0x03)
                        $safeName = Sanitize-FileName $fileName
                        $fullPath = Join-Path $MarkdownDir $safeName
                        if (-not (Test-Path $fullPath) -and -not $safeName.EndsWith(".md")) {
                            $tryMd = Join-Path $MarkdownDir ($safeName + ".md")
                            if (Test-Path $tryMd) {
                                $safeName = $safeName + ".md"
                                $fullPath = $tryMd
                            }
                        }
                        if (-not (Test-Path $fullPath)) {
                            Write-Host "[GET] File not found: $safeName" -ForegroundColor Red
                            Send-Byte $stream 0x15 # NAK
                            continue
                        }

                        $rawText = [System.IO.File]::ReadAllText($fullPath, [System.Text.Encoding]::UTF8)
                        $lines = Normalize-And-SplitLines $rawText

                        Write-Host "[GET] Streaming '$safeName' ($($lines.Count) lines) to C64 REU..." -ForegroundColor Green
                        $countLo = [byte]($lines.Count -band 0xFF)
                        $countHi = [byte](($lines.Count -shr 8) -band 0xFF)
                        if (-not (Send-ByteWithAck $stream 0x06)) { continue }
                        if (-not (Send-ByteWithAck $stream $countLo)) { continue }
                        if (-not (Send-ByteWithAck $stream $countHi)) { continue }

                        $transferOk = $true
                        foreach ($line in $lines) {
                            $asciiBytes = [System.Text.Encoding]::ASCII.GetBytes($line)
                            $llen = [Math]::Min(254, $asciiBytes.Length)
                            [byte]$csum = $llen
                            $pkt = New-Object byte[] ($llen + 2)
                            $pkt[0] = [byte]$llen
                            for ($i = 0; $i -lt $llen; $i++) {
                                $b = $asciiBytes[$i]
                                $pkt[$i + 1] = $b
                                $csum = $csum -bxor $b
                            }
                            $pkt[$llen + 1] = $csum

                            $sentLine = $false
                            for ($attempt = 0; $attempt -lt 5; $attempt++) {
                                $stream.Write($pkt, 0, $pkt.Length)
                                $stream.Flush()
                                $resp = Read-ExactBytes $stream 1 5000
                                if ($null -eq $resp) { break }
                                if ($resp[0] -eq 0x06) {
                                    $sentLine = $true
                                    break
                                }
                                Start-Sleep -Milliseconds 5
                            }
                            if (-not $sentLine) {
                                $transferOk = $false
                                break
                            }
                        }
                        if ($transferOk) {
                            Write-Host "[GET] Completed transfer of '$safeName' ($($lines.Count) lines)." -ForegroundColor Green
                        } else {
                            Write-Host "[GET] Transfer interrupted for '$safeName'." -ForegroundColor Red
                        }
                    }
                    4 { # CMD_PUT / Save File (0x04)
                        $safeName = Sanitize-FileName $fileName
                        $fullPath = Join-Path $MarkdownDir $safeName
                        Write-Host "[PUT] Receiving '$safeName' from C64..." -ForegroundColor Cyan

                        # Send ACK for header
                        Send-Byte $stream 0x06

                        $cntBytes = Read-ExactBytes $stream 2 5000
                        if ($null -eq $cntBytes) { break }
                        $totalLines = [int]$cntBytes[0] -bor ([int]$cntBytes[1] -shl 8)

                        # Send ACK for line count
                        Send-Byte $stream 0x06

                        $outLines = New-Object System.Collections.Generic.List[string]
                        for ($idx = 0; $idx -lt $totalLines; $idx++) {
                            $lenBuf = Read-ExactBytes $stream 1 5000
                            if ($null -eq $lenBuf) { break }
                            $llen = [int]$lenBuf[0]
                            $lineStr = ""
                            if ($llen -gt 0) {
                                $lineBytes = Read-ExactBytes $stream $llen 5000
                                if ($null -eq $lineBytes) { break }
                                $lineStr = [System.Text.Encoding]::ASCII.GetString($lineBytes)
                            }
                            $csumBuf = Read-ExactBytes $stream 1 5000
                            $outLines.Add($lineStr)

                            # ACK each line
                            Send-Byte $stream 0x06
                        }

                        $finalContent = [string]::Join("`n", $outLines) + "`n"
                        [System.IO.File]::WriteAllText($fullPath, $finalContent, (New-Object System.Text.UTF8Encoding($false)))
                        Write-Host "[PUT] Saved '$fullPath' ($($outLines.Count) lines)!" -ForegroundColor Green
                    }
                }
            }
        } catch {
            Write-Host "[SERVER] Connection closed: $($_.Exception.Message)" -ForegroundColor DarkYellow
        } finally {
            $client.Close()
        }
    }
} finally {
    $listener.Stop()
}
