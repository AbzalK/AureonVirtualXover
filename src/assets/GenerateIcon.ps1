# Rebuild the Explorer icon from the vector logo in StudioBrand.h.
Add-Type -AssemblyName System.Drawing
$frames = @()
foreach ($size in @(16, 24, 32, 48, 64, 128, 256)) {
    $bitmap = [System.Drawing.Bitmap]::new($size, $size)
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.ScaleTransform($size / 100.0, $size / 100.0)
    $frame = [System.Drawing.Drawing2D.GraphicsPath]::new()
    $frame.AddArc(0.5, 0.5, 29, 29, 180, 90)
    $frame.AddArc(70.5, 0.5, 29, 29, 270, 90)
    $frame.AddArc(70.5, 70.5, 29, 29, 0, 90)
    $frame.AddArc(0.5, 70.5, 29, 29, 90, 90)
    $frame.CloseFigure()
    $g.FillPath([System.Drawing.Brushes]::Black, $frame)
    $pen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(221,181,79), 0.85)
    $g.DrawPath($pen, $frame)
    $pen.Dispose()
    $curves = @(
        @{ Color = @(255,26,39); Width = 1.9; Points = @(4,14.4,20,14.4,29,11,36,49,39,68,41,83,44.2,91) },
        @{ Color = @(0,238,38); Width = 1.5; Points = @(4.7,90.8,28,34,26,21.8,50,21.8,74,21.8,72,34,95.3,90.8) },
        @{ Color = @(0,194,229); Width = 1.9; Points = @(55.5,91,60,79,61,45,70,28,78,13,85,14.4,96,14.4) }
    )
    foreach ($curve in $curves) {
        $points = for ($i = 0; $i -lt $curve.Points.Count; $i += 2) {
            [System.Drawing.PointF]::new($curve.Points[$i], $curve.Points[$i+1])
        }
        $pen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb($curve.Color[0],$curve.Color[1],$curve.Color[2]), $curve.Width)
        $pen.StartCap = $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
        $g.DrawBeziers($pen, [System.Drawing.PointF[]]$points)
        $pen.Dispose()
    }
    $stream = [System.IO.MemoryStream]::new()
    $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $frames += @{ Size = $size; Bytes = $stream.ToArray() }
    $stream.Dispose(); $frame.Dispose(); $g.Dispose(); $bitmap.Dispose()
}
$output = [System.IO.File]::Create((Join-Path $PSScriptRoot 'Aureon.ico'))
$writer = [System.IO.BinaryWriter]::new($output)
try {
    $writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$frames.Count)
    $offset = 6 + 16 * $frames.Count
    foreach ($frame in $frames) {
        $dimension = if ($frame.Size -eq 256) { 0 } else { $frame.Size }
        $writer.Write([byte]$dimension); $writer.Write([byte]$dimension)
        $writer.Write([byte]0); $writer.Write([byte]0)
        $writer.Write([uint16]1); $writer.Write([uint16]32)
        $writer.Write([uint32]$frame.Bytes.Length); $writer.Write([uint32]$offset)
        $offset += $frame.Bytes.Length
    }
    foreach ($frame in $frames) { $writer.Write([byte[]]$frame.Bytes) }
} finally { $writer.Dispose(); $output.Dispose() }
