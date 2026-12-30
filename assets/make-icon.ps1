#Requires -Version 5.1
# Draws the Bloodify app mark and writes assets\app.ico and assets\app-icon.png.
# The mark is a bold near-white geometric "B" on a Blood red rounded tile.
# Run from anywhere: powershell -NoProfile -ExecutionPolicy Bypass -File assets\make-icon.ps1

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$outDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$masterSize = 256
$icoSizes = @(16, 24, 32, 48, 64, 128, 256)

$red = [System.Drawing.ColorTranslator]::FromHtml("#dc1f3a")
$ink = [System.Drawing.ColorTranslator]::FromHtml("#fafafa")

function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
        $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
        $g.Clear([System.Drawing.Color]::Transparent)
        $scale = $size / 256.0
        $g.ScaleTransform($scale, $scale)

        # Rounded tile, 8 units of transparent margin at 256.
        $tile = New-Object System.Drawing.Drawing2D.GraphicsPath
        $x = 8; $y = 8; $w = 240; $h = 240; $r = 54; $d = 2 * $r
        $tile.AddArc($x, $y, $d, $d, 180, 90)
        $tile.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
        $tile.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
        $tile.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
        $tile.CloseFigure()
        $redBrush = New-Object System.Drawing.SolidBrush $red
        $g.FillPath($redBrush, $tile)

        # Geometric "B": stem and two open bowls drawn as one 30-unit stroke.
        $pen = New-Object System.Drawing.Pen $ink, 30
        $pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
        $pen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
        $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round

        $stem = New-Object System.Drawing.Drawing2D.GraphicsPath
        $stem.AddLine(80, 59, 80, 197)
        $g.DrawPath($pen, $stem)

        $top = New-Object System.Drawing.Drawing2D.GraphicsPath
        $top.AddLine(80, 59, 134, 59)
        $top.AddArc(101, 59, 66, 66, -90, 180)
        $top.AddLine(134, 125, 80, 125)
        $g.DrawPath($pen, $top)

        $bottom = New-Object System.Drawing.Drawing2D.GraphicsPath
        $bottom.AddLine(80, 125, 142, 125)
        $bottom.AddArc(106, 125, 72, 72, -90, 180)
        $bottom.AddLine(142, 197, 80, 197)
        $g.DrawPath($pen, $bottom)
    } finally {
        $g.Dispose()
    }
    return $bmp
}

function Get-PngBytes([System.Drawing.Bitmap]$bitmap) {
    $stream = New-Object System.IO.MemoryStream
    try {
        $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
        return ,$stream.ToArray()
    } finally {
        $stream.Dispose()
    }
}

# A classic 32-bit BGRA DIB icon image: BITMAPINFOHEADER, bottom-up XOR pixels, 1-bit AND mask.
function Get-DibBytes([System.Drawing.Bitmap]$bitmap) {
    $w = $bitmap.Width
    $h = $bitmap.Height
    $rect = New-Object System.Drawing.Rectangle 0, 0, $w, $h
    $data = $bitmap.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $stride = $w * 4
        $pixels = New-Object byte[] ($stride * $h)
        for ($row = 0; $row -lt $h; $row++) {
            $src = [System.IntPtr]::Add($data.Scan0, $row * $data.Stride)
            [System.Runtime.InteropServices.Marshal]::Copy($src, $pixels, $row * $stride, $stride)
        }
    } finally {
        $bitmap.UnlockBits($data)
    }

    $maskStride = [int]([Math]::Floor(($w + 31) / 32) * 4)
    $out = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter $out
    try {
        $bw.Write([uint32]40)
        $bw.Write([int32]$w)
        $bw.Write([int32]($h * 2))
        $bw.Write([uint16]1)
        $bw.Write([uint16]32)
        $bw.Write([uint32]0)
        $bw.Write([uint32]($stride * $h + $maskStride * $h))
        $bw.Write([uint32]0)
        $bw.Write([uint32]0)
        $bw.Write([uint32]0)
        $bw.Write([uint32]0)

        for ($row = $h - 1; $row -ge 0; $row--) {
            $bw.Write($pixels, $row * $stride, $stride)
        }
        for ($row = $h - 1; $row -ge 0; $row--) {
            $mask = New-Object byte[] $maskStride
            for ($col = 0; $col -lt $w; $col++) {
                $alpha = $pixels[$row * $stride + $col * 4 + 3]
                if ($alpha -lt 128) {
                    $byteIndex = [int][Math]::Floor($col / 8)
                    $bitIndex = $col % 8
                    $mask[$byteIndex] = [byte]($mask[$byteIndex] -bor (0x80 -shr $bitIndex))
                }
            }
            $bw.Write($mask, 0, $maskStride)
        }
        $bw.Flush()
        return ,$out.ToArray()
    } finally {
        $bw.Dispose()
        $out.Dispose()
    }
}

$images = @()
foreach ($size in $icoSizes) {
    $bmp = New-IconBitmap $size
    try {
        if ($size -eq $masterSize) {
            $bytes = [byte[]](Get-PngBytes $bmp)
            $kind = "png"
        } else {
            $bytes = [byte[]](Get-DibBytes $bmp)
            $kind = "dib"
        }
        $images += [pscustomobject]@{ Size = $size; Kind = $kind; Bytes = $bytes }
    } finally {
        $bmp.Dispose()
    }
}

$icoPath = Join-Path $outDir "app.ico"
$fs = [System.IO.File]::Create($icoPath)
$bw = New-Object System.IO.BinaryWriter $fs
try {
    $bw.Write([uint16]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]$images.Count)
    $offset = 6 + 16 * $images.Count
    foreach ($img in $images) {
        $dim = if ($img.Size -ge 256) { 0 } else { $img.Size }
        $bw.Write([byte]$dim)
        $bw.Write([byte]$dim)
        $bw.Write([byte]0)
        $bw.Write([byte]0)
        $bw.Write([uint16]1)
        $bw.Write([uint16]32)
        $bw.Write([uint32]$img.Bytes.Length)
        $bw.Write([uint32]$offset)
        $offset += $img.Bytes.Length
    }
    foreach ($img in $images) {
        $bytes = [byte[]]$img.Bytes
        $bw.Write($bytes, 0, $bytes.Length)
    }
    $bw.Flush()
} finally {
    $bw.Dispose()
    $fs.Dispose()
}

$pngPath = Join-Path $outDir "app-icon.png"
$master = New-IconBitmap $masterSize
try {
    $master.Save($pngPath, [System.Drawing.Imaging.ImageFormat]::Png)
} finally {
    $master.Dispose()
}

Write-Host "Wrote $icoPath ($((Get-Item $icoPath).Length) bytes, $($icoSizes -join ', ') px)"
Write-Host "Wrote $pngPath"
