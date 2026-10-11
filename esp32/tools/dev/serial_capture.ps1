# Capture ESP32 boot log: pulse the reset line, then read for N seconds.
# Usage: serial_capture.ps1 -Port COM11 -Seconds 25
param([string]$Port = "COM11", [int]$Seconds = 25, [int]$Baud = 115200)

$p = New-Object System.IO.Ports.SerialPort $Port, $Baud, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$p.ReadTimeout = 500
$p.Open()

# Hard reset: EN is driven by RTS on the USB-serial bridge.
$p.DtrEnable = $false
$p.RtsEnable = $true
Start-Sleep -Milliseconds 150
$p.RtsEnable = $false
Start-Sleep -Milliseconds 100
$p.DiscardInBuffer()

$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalSeconds -lt $Seconds) {
    try { Write-Output $p.ReadLine() } catch [TimeoutException] { }
}
$p.Close()
