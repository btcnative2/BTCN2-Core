# Copyright (c) 2026 BTC Native2 contributors
# Convert the supplied BTC Native2 PNG into a multi-resolution Windows icon.
param([string]$PngPath = '')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$iconDir = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\src\qt\res\icons'))
if (!$PngPath) { $PngPath = Join-Path $iconDir 'btcnative2.png' }
$PngPath = [IO.Path]::GetFullPath($PngPath)
if (!(Test-Path -LiteralPath $PngPath -PathType Leaf)) { throw "Logo PNG not found: $PngPath" }
$icoPath = Join-Path $iconDir 'btcnative2.ico'

$source = [System.Drawing.Bitmap]::new($PngPath)
try {
    if ($source.Width -ne $source.Height) { throw 'The logo PNG must be square.' }
    $sizes = @(256, 64, 48, 32, 16)
    $images = @()
    foreach ($size in $sizes) {
        $bitmap = [System.Drawing.Bitmap]::new($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        $stream = [IO.MemoryStream]::new()
        try {
            $graphics.Clear([System.Drawing.Color]::Transparent)
            $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $graphics.DrawImage($source, 0, 0, $size, $size)
            $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
            $images += ,$stream.ToArray()
        } finally {
            $stream.Dispose(); $graphics.Dispose(); $bitmap.Dispose()
        }
    }

    $output = [IO.File]::Create($icoPath)
    $writer = [IO.BinaryWriter]::new($output)
    try {
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]$sizes.Count)
        $offset = 6 + 16 * $sizes.Count
        for ($i = 0; $i -lt $sizes.Count; $i++) {
            $writer.Write([byte]($sizes[$i] % 256))
            $writer.Write([byte]($sizes[$i] % 256))
            $writer.Write([byte]0)
            $writer.Write([byte]0)
            $writer.Write([uint16]1)
            $writer.Write([uint16]32)
            $writer.Write([uint32]$images[$i].Length)
            $writer.Write([uint32]$offset)
            $offset += $images[$i].Length
        }
        foreach ($bytes in $images) { $writer.Write([byte[]]$bytes) }
    } finally {
        $writer.Dispose(); $output.Dispose()
    }
} finally {
    $source.Dispose()
}

Write-Host "Created $icoPath from $PngPath"
