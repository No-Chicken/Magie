param([string]$OutputDir = "")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
if (-not $OutputDir) {
    $OutputDir = Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot "../../.."))) "build/host-tests"
}
$states = @("search", "firmware_receiving", "failure")
$titles = @("SEARCHING", "TRANSFERRING 66%", "TRANSFER FAILED")
$canvas = New-Object System.Drawing.Bitmap 1494, 556
$graphics = [System.Drawing.Graphics]::FromImage($canvas)
$font = New-Object System.Drawing.Font "Segoe UI", 18
$brush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(40, 45, 55))
$pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(155, 160, 170)), 1
$format = New-Object System.Drawing.StringFormat
$format.Alignment = [System.Drawing.StringAlignment]::Center
try {
    $graphics.Clear([System.Drawing.Color]::FromArgb(235, 237, 241))
    for ($i = 0; $i -lt $states.Length; $i++) {
        $frame = [System.Drawing.Image]::FromFile((Join-Path $OutputDir ($states[$i] + ".bmp")))
        $clip = New-Object System.Drawing.Drawing2D.GraphicsPath
        try {
            if ($frame.Width -ne 466 -or $frame.Height -ne 466) { throw "Expected a 466x466 LVGL frame" }
            $frame.Save((Join-Path $OutputDir ($states[$i] + ".png")), [System.Drawing.Imaging.ImageFormat]::Png)
            $x = 16 + $i * 498
            $titleRect = New-Object System.Drawing.RectangleF $x, 10, 466, 38
            $graphics.DrawString($titles[$i], $font, $brush, $titleRect, $format)
            $clip.AddEllipse($x, 64, 466, 466)
            $graphics.SetClip($clip)
            # Keep framebuffer pixels 1:1; only mask outside the circular display.
            $graphics.DrawImageUnscaled($frame, $x, 64)
            $graphics.ResetClip()
            $graphics.DrawEllipse($pen, $x, 64, 466, 466)
        } finally { $clip.Dispose(); $frame.Dispose() }
    }
    $canvas.Save((Join-Path $OutputDir "transfer_preview.png"), [System.Drawing.Imaging.ImageFormat]::Png)
} finally {
    $graphics.Dispose(); $canvas.Dispose(); $font.Dispose()
    $brush.Dispose(); $pen.Dispose(); $format.Dispose()
}
$assetFrame = [System.Drawing.Image]::FromFile((Join-Path $OutputDir "asset_receiving.bmp"))
try { $assetFrame.Save((Join-Path $OutputDir "asset_receiving.png"), [System.Drawing.Imaging.ImageFormat]::Png) }
finally { $assetFrame.Dispose() }
Write-Output (Join-Path $OutputDir "transfer_preview.png")
