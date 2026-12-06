# Compile bundled single-path SVGs into native GDI+ vector path resources.
# The original SVGs and their licenses live in src/icons.
# Fluent UI System Icons a3de63245b4fa49c30e20d9838593a105affe774
# GitHub Octicons 3373ca66d742139a82ba6cac8e25bde287b79c15
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore,WindowsBase
$dir = Join-Path $PSScriptRoot '../src/icons'
foreach ($file in Get-ChildItem $dir -Filter '*.svg') {
    [xml]$svg = [IO.File]::ReadAllText($file.FullName)
    $path = $svg.svg.path
    $box = $svg.svg.viewBox -split ' '
    if (@($path).Count -ne 1 -or $box.Count -ne 4 -or $box[0] -ne '0' -or $box[1] -ne '0' -or $box[2] -ne $box[3]) {
        throw "Unsupported SVG structure in $($file.Name)"
    }
    $rule = if ($path.'fill-rule' -eq 'evenodd') { 'F0 ' } else { 'F1 ' }
    $geometry = [Windows.Media.Geometry]::Parse($rule + $path.d)
    $outline = $geometry.GetOutlinedPathGeometry(0.001,[Windows.Media.ToleranceType]::Absolute)
    $points = [Collections.Generic.List[Windows.Point]]::new()
    $types = [Collections.Generic.List[byte]]::new()
    foreach ($figure in $outline.Figures) {
        $points.Add($figure.StartPoint)
        $types.Add(0)
        foreach ($segment in $figure.Segments) {
            switch ($segment.GetType().Name) {
                'LineSegment' { $points.Add($segment.Point); $types.Add(1) }
                'PolyLineSegment' { foreach ($p in $segment.Points) { $points.Add($p); $types.Add(1) } }
                'BezierSegment' { foreach ($p in $segment.Point1,$segment.Point2,$segment.Point3) { $points.Add($p); $types.Add(3) } }
                'PolyBezierSegment' { foreach ($p in $segment.Points) { $points.Add($p); $types.Add(3) } }
                default { throw "Unsupported segment in $($file.Name)" }
            }
        }
        if ($figure.IsClosed) { $types[$types.Count-1] = $types[$types.Count-1] -bor 0x80 }
    }
    $output = [IO.BinaryWriter]::new([IO.File]::Create([IO.Path]::ChangeExtension($file.FullName,'.path')))
    try {
        $output.Write([int]$box[2])
        $output.Write([int]$points.Count)
        $output.Write([int]($outline.FillRule -eq 'Nonzero'))
        foreach ($p in $points) { $output.Write([single]$p.X); $output.Write([single]$p.Y) }
        $output.Write($types.ToArray())
    } finally { $output.Dispose() }
}
