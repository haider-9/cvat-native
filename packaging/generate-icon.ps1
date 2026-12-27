# Regenerate the PNG and multi-resolution Windows icon from the same geometry
# used in cvat-native.svg. Run on Windows with PowerShell.
Add-Type -AssemblyName System.Drawing

function New-RoundedRect([float]$x, [float]$y, [float]$size, [float]$radius) {
    $path = [System.Drawing.Drawing2D.GraphicsPath]::new()
    $diameter = 2 * $radius
    $path.AddArc($x, $y, $diameter, $diameter, 180, 90)
    $path.AddArc($x + $size - $diameter, $y, $diameter, $diameter, 270, 90)
    $path.AddArc($x + $size - $diameter, $y + $size - $diameter, $diameter, $diameter, 0, 90)
    $path.AddArc($x, $y + $size - $diameter, $diameter, $diameter, 90, 90)
    $path.CloseFigure()
    return $path
}

$master = [System.Drawing.Bitmap]::new(1024, 1024, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$graphics = [System.Drawing.Graphics]::FromImage($master)
$graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$graphics.ScaleTransform(4, 4)
$background = [System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml('#1d1d1d'))
$accent = [System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml('#ff8734'))
$pen = [System.Drawing.Pen]::new([System.Drawing.ColorTranslator]::FromHtml('#f7f4ee'), 24)
$pen.StartCap = $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
$pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
$bgPath = New-RoundedRect 0 0 256 50
$accentPath = New-RoundedRect 177 177 34 6
$graphics.FillPath($background, $bgPath)
foreach ($points in @(
    @(62, 102, 62, 62, 102, 62),
    @(154, 62, 194, 62, 194, 102),
    @(62, 154, 62, 194, 102, 194)
)) {
    $line = [System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new($points[0], $points[1]),
        [System.Drawing.PointF]::new($points[2], $points[3]),
        [System.Drawing.PointF]::new($points[4], $points[5])
    )
    $graphics.DrawLines($pen, $line)
}
$graphics.FillPath($accent, $accentPath)
$graphics.Dispose()
$background.Dispose(); $accent.Dispose(); $pen.Dispose(); $bgPath.Dispose(); $accentPath.Dispose()

$images = @()
foreach ($size in @(16, 24, 32, 48, 64, 128, 256)) {
    $bitmap = [System.Drawing.Bitmap]::new($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $canvas = [System.Drawing.Graphics]::FromImage($bitmap)
    $canvas.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $canvas.DrawImage($master, 0, 0, $size, $size)
    $canvas.Dispose()
    if ($size -eq 256) { $bitmap.Save((Join-Path $PSScriptRoot 'cvat-native.png'), [System.Drawing.Imaging.ImageFormat]::Png) }
    $stream = [System.IO.MemoryStream]::new()
    $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $images += ,@{ Size = $size; Data = $stream.ToArray() }
    $stream.Dispose(); $bitmap.Dispose()
}
$master.Dispose()

$file = [System.IO.File]::Create((Join-Path $PSScriptRoot 'cvat-native.ico'))
$writer = [System.IO.BinaryWriter]::new($file)
$writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($image in $images) {
    $dimension = if ($image.Size -eq 256) { 0 } else { $image.Size }
    $writer.Write([byte]$dimension); $writer.Write([byte]$dimension)
    $writer.Write([byte]0); $writer.Write([byte]0)
    $writer.Write([uint16]1); $writer.Write([uint16]32)
    $writer.Write([uint32]$image.Data.Length); $writer.Write([uint32]$offset)
    $offset += $image.Data.Length
}
foreach ($image in $images) { $writer.Write([byte[]]$image.Data) }
$writer.Dispose()
