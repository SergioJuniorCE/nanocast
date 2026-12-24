# Regenerates res/nanocast.ico: a dark rounded square with a light diamond ring.
Add-Type -AssemblyName System.Drawing
$ErrorActionPreference = 'Stop'

function New-IconBitmap([int]$Size) {
    $bmp = New-Object System.Drawing.Bitmap $Size, $Size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $r = $Size * 0.22
    $d = $r * 2
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc(0, 0, $d, $d, 180, 90)
    $path.AddArc($Size - $d, 0, $d, $d, 270, 90)
    $path.AddArc($Size - $d, $Size - $d, $d, $d, 0, 90)
    $path.AddArc(0, $Size - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    $bgColor = [System.Drawing.Color]::FromArgb(255, 30, 30, 32)
    $bg = New-Object System.Drawing.SolidBrush $bgColor
    $g.FillPath($bg, $path)

    $c = $Size / 2.0
    $outer = $Size * 0.34
    $inner = $Size * 0.13
    $light = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 238, 238, 240))
    $dark = New-Object System.Drawing.SolidBrush $bgColor
    $outerPts = [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF $c, ($c - $outer)),
        (New-Object System.Drawing.PointF ($c + $outer), $c),
        (New-Object System.Drawing.PointF $c, ($c + $outer)),
        (New-Object System.Drawing.PointF ($c - $outer), $c)
    )
    $innerPts = [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF $c, ($c - $inner)),
        (New-Object System.Drawing.PointF ($c + $inner), $c),
        (New-Object System.Drawing.PointF $c, ($c + $inner)),
        (New-Object System.Drawing.PointF ($c - $inner), $c)
    )
    $g.FillPolygon($light, $outerPts)
    $g.FillPolygon($dark, $innerPts)

    $g.Dispose(); $path.Dispose(); $bg.Dispose(); $light.Dispose(); $dark.Dispose()
    return $bmp
}

function Get-BmpEntry($Bmp, [int]$Size) {
    $maskStride = [int]([Math]::Floor(($Size + 31) / 32) * 4)
    $ms = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter $ms
    $w.Write([uint32]40)
    $w.Write([int32]$Size)
    $w.Write([int32]($Size * 2))
    $w.Write([uint16]1)
    $w.Write([uint16]32)
    $w.Write([uint32]0)
    $w.Write([uint32]($Size * $Size * 4 + $maskStride * $Size))
    $w.Write([int32]0); $w.Write([int32]0)
    $w.Write([uint32]0); $w.Write([uint32]0)

    for ($y = $Size - 1; $y -ge 0; --$y) {
        for ($x = 0; $x -lt $Size; ++$x) {
            $c = $Bmp.GetPixel($x, $y)
            $w.Write([byte]$c.B)
            $w.Write([byte]$c.G)
            $w.Write([byte]$c.R)
            $w.Write([byte]$c.A)
        }
    }
    for ($y = $Size - 1; $y -ge 0; --$y) {
        $maskBits = New-Object System.Collections.Generic.List[byte]
        for ($byteIndex = 0; $byteIndex -lt $maskStride; ++$byteIndex) { $maskBits.Add(0) }
        for ($x = 0; $x -lt $Size; ++$x) {
            if ($Bmp.GetPixel($x, $y).A -lt 128) {
                $byteIndex = [int][Math]::Floor($x / 8)
                $maskBits[$byteIndex] = $maskBits[$byteIndex] -bor (0x80 -shr ($x % 8))
            }
        }
        foreach ($b in $maskBits) { $w.Write([byte]$b) }
    }
    $w.Dispose()
    return , $ms.ToArray()
}

function Get-PngEntry($Bmp) {
    $ms = New-Object System.IO.MemoryStream
    $Bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    return , $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$images = @()
foreach ($size in $sizes) {
    $bmp = New-IconBitmap $size
    if ($size -ge 256) { $data = Get-PngEntry $bmp } else { $data = Get-BmpEntry $bmp $size }
    $images += [pscustomobject]@{ Size = $size; Data = $data }
    $bmp.Dispose()
}

$out = Join-Path $PSScriptRoot 'nanocast.ico'
$fs = [System.IO.File]::Create($out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([uint16]0)
$w.Write([uint16]1)
$w.Write([uint16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($image in $images) {
    $size = $image.Size; $data = $image.Data
    $w.Write([byte]$(if ($size -ge 256) { 0 } else { $size }))
    $w.Write([byte]$(if ($size -ge 256) { 0 } else { $size }))
    $w.Write([byte]0)
    $w.Write([byte]0)
    $w.Write([uint16]1)
    $w.Write([uint16]32)
    $w.Write([uint32]$data.Length)
    $w.Write([uint32]$offset)
    $offset += $data.Length
}
foreach ($image in $images) { $w.Write([byte[]]$image.Data) }
$w.Dispose()
$fs.Dispose()
Write-Host "Wrote $out"
