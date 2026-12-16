# Makes the program's icon file src/app/ProjectZero.ico from a square picture (PNG, any size; the project's
# artwork is 2000x2000). The .ico holds the sizes Windows asks for (16 to 256 pixels), each as a PNG picture,
# scaled with high-quality bicubic filtering. src/app/ProjectZero.rc builds it into ProjectZero.exe, and SDL uses
# the program's first icon for its windows, so the window and the taskbar show it too.
#
# usage (Windows PowerShell, from the repository folder):
#   powershell -ExecutionPolicy Bypass -File tools/package/make_icon.ps1 <picture.png> [src/app/ProjectZero.ico]
param(
  [Parameter(Mandatory = $true)][string]$Source,
  [string]$Out = "src/app/ProjectZero.ico"
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$sizes = @(256, 128, 96, 64, 48, 40, 32, 24, 20, 16)
$src = [System.Drawing.Image]::FromFile((Resolve-Path $Source))
$pngs = @()
foreach ($s in $sizes) {
  $bmp = New-Object System.Drawing.Bitmap($s, $s, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
  $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
  $g.DrawImage($src, 0, 0, $s, $s)
  $g.Dispose()
  $ms = New-Object System.IO.MemoryStream
  $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  $pngs += , $ms.ToArray()
}
$src.Dispose()

# The .ico file: a 6-byte header, one 16-byte entry per picture, then the pictures (PNG data, allowed since Windows
# Vista). Width / height 0 in an entry means 256.
$ico = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter($ico)
$w.Write([UInt16]0); $w.Write([UInt16]1); $w.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]; $len = $pngs[$i].Length
  $d = if ($s -ge 256) { 0 } else { $s }
  $w.Write([Byte]$d); $w.Write([Byte]$d); $w.Write([Byte]0); $w.Write([Byte]0)
  $w.Write([UInt16]1); $w.Write([UInt16]32); $w.Write([UInt32]$len); $w.Write([UInt32]$offset)
  $offset += $len
}
foreach ($p in $pngs) { $w.Write($p) }
$w.Flush()
[System.IO.File]::WriteAllBytes($Out, $ico.ToArray())
Write-Output ("{0}: {1} pictures ({2}), {3} bytes" -f $Out, $sizes.Count, ($sizes -join ", "), $ico.Length)
