# convert_icons.ps1 — Convert PNG images in imgs/ to multi-size ICO files
# Output: src/gui/app.ico, src/gui/client.ico, src/gui/server.ico
#
# Sizes: 16x16 (DIB), 32x32 (DIB), 48x48 (DIB), 256x256 (PNG-in-ICO)

param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

Add-Type -AssemblyName System.Drawing

function ConvertPngToIco([string]$InputPng, [string]$OutputIco) {
    $src = [System.Drawing.Image]::FromFile([IO.Path]::GetFullPath($InputPng))

    $sizes_dib = @(16, 32, 48)
    $all_entries = @()

    foreach ($sz in $sizes_dib) {
        $b = New-Object System.Drawing.Bitmap($sz, $sz)
        $g = [System.Drawing.Graphics]::FromImage($b)
        $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.DrawImage($src, 0, 0, $sz, $sz)
        $g.Dispose()

        $rect   = New-Object System.Drawing.Rectangle(0, 0, $sz, $sz)
        $bd     = $b.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                              [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $stride = [Math]::Abs($bd.Stride)
        $raw    = New-Object byte[]($stride * $sz)
        [System.Runtime.InteropServices.Marshal]::Copy($bd.Scan0, $raw, 0, $raw.Length)
        $b.UnlockBits($bd); $b.Dispose()

        # DIB requires bottom-up row order
        $flipped = New-Object byte[]($sz * $sz * 4)
        for ($row = 0; $row -lt $sz; $row++) {
            [Array]::Copy($raw, ($sz - 1 - $row) * $stride, $flipped, $row * $sz * 4, $sz * 4)
        }

        $ms = New-Object System.IO.MemoryStream
        $bw = New-Object System.IO.BinaryWriter($ms)
        $bw.Write([int32]40)
        $bw.Write([int32]$sz)
        $bw.Write([int32]($sz * 2))   # biHeight doubled (XOR + AND mask)
        $bw.Write([uint16]1)          # biPlanes
        $bw.Write([uint16]32)         # biBitCount
        $bw.Write([int32]0)           # biCompression = BI_RGB
        $bw.Write([int32]($sz*$sz*4)) # biSizeImage
        $bw.Write([int32]0); $bw.Write([int32]0)
        $bw.Write([int32]0); $bw.Write([int32]0)
        $bw.Write($flipped)
        $andRow = [int]([Math]::Ceiling($sz / 32.0)) * 4  # padded to DWORD
        $bw.Write((New-Object byte[]($andRow * $sz)))
        $bw.Flush()
        $all_entries += @{ Size = $sz; Data = $ms.ToArray() }
        $bw.Close()
    }

    # 256x256 as PNG-in-ICO (Vista+)
    $b = New-Object System.Drawing.Bitmap(256, 256)
    $g = [System.Drawing.Graphics]::FromImage($b)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.DrawImage($src, 0, 0, 256, 256)
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $b.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $b.Dispose()
    $all_entries += @{ Size = 256; Data = $ms.ToArray() }
    $ms.Dispose()

    $src.Dispose()

    # Write ICO file
    $n      = $all_entries.Count
    $offset = 6 + $n * 16          # ICONDIR(6) + n*ICONDIRENTRY(16)

    $fs = [System.IO.File]::Create([IO.Path]::GetFullPath($OutputIco))
    $fw = New-Object System.IO.BinaryWriter($fs)

    # ICONDIR
    $fw.Write([uint16]0)   # Reserved
    $fw.Write([uint16]1)   # Type = 1 (icon)
    $fw.Write([uint16]$n)  # Count

    # ICONDIRENTRY for each image
    foreach ($e in $all_entries) {
        $sb = if ($e.Size -ge 256) { [byte]0 } else { [byte]$e.Size }
        $fw.Write($sb); $fw.Write($sb)
        $fw.Write([byte]0); $fw.Write([byte]0)
        $fw.Write([uint16]1)                    # Planes
        $fw.Write([uint16]32)                   # BitCount
        $fw.Write([uint32]$e.Data.Length)
        $fw.Write([uint32]$offset)
        $offset += $e.Data.Length
    }

    foreach ($e in $all_entries) { $fw.Write($e.Data) }
    $fw.Flush(); $fw.Close()

    $leaf = [IO.Path]::GetFileName($OutputIco)
    Write-Host "[INFO]  Created $leaf ($n sizes: 16, 32, 48, 256)"
}

$imgDir = Join-Path $Root "imgs"
$outDir = Join-Path $Root "src\gui"

foreach ($name in @("app","client","server")) {
    ConvertPngToIco (Join-Path $imgDir "$name.png") (Join-Path $outDir "$name.ico")
}
