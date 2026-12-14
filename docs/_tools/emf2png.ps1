Add-Type -AssemblyName System.Drawing
$src = "F:\Project\VS_Project\SITTool\docs\_src\plan\media"
$dst = "F:\Project\VS_Project\SITTool\docs\_src\plan\png"
New-Item -ItemType Directory -Force -Path $dst | Out-Null
$log = @()
foreach ($f in Get-ChildItem "$src\*.emf") {
  try {
    $img = [System.Drawing.Image]::FromFile($f.FullName)
    $w = [int]($img.Width * 3); $h = [int]($img.Height * 3)
    if ($w -lt 200) { $w = [int]($img.Width * 6); $h = [int]($img.Height * 6) }
    if ($w -gt 4000) { $sc = 4000.0 / $img.Width; $w = 4000; $h = [int]($img.Height * $sc) }
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $bmp.SetResolution(300, 300)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::White)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.DrawImage($img, 0, 0, $w, $h)
    $g.Dispose()
    $out = Join-Path $dst ($f.BaseName + ".png")
    $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose(); $img.Dispose()
    $log += "OK  $($f.BaseName)  $($f.Length) -> ${w}x${h}"
  } catch { $log += "ERR $($f.BaseName) : $_" }
}
[System.IO.File]::WriteAllText("F:\Project\VS_Project\SITTool\docs\_src\plan\emf_convert.log", ($log -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
