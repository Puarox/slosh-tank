param(
    [Parameter(Mandatory = $true)][string]$InputPpm,
    [Parameter(Mandatory = $true)][string]$OutputPng,
    [int]$Scale = 6
)

# Development helper used to inspect the text-free tank layer. Writes through
# System.Drawing so the image is a regular, unencrypted PNG on managed PCs.
Add-Type -AssemblyName System.Drawing
$raw = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $InputPpm))
$cursor = 0
function Read-PpmToken {
    while ($cursor -lt $raw.Length) {
        $c = [int]$raw[$cursor]
        if ($c -eq 35) { while ($cursor -lt $raw.Length -and $raw[$cursor] -ne 10) { $script:cursor++ } }
        elseif ($c -le 32) { $script:cursor++ }
        else { break }
    }
    $start = $cursor
    while ($cursor -lt $raw.Length -and $raw[$cursor] -gt 32) { $script:cursor++ }
    return [Text.Encoding]::ASCII.GetString($raw, $start, $cursor - $start)
}
$magic = Read-PpmToken
if ($magic -ne 'P6') { throw "Unsupported PPM magic: $magic" }
$w = [int](Read-PpmToken)
$h = [int](Read-PpmToken)
$max = [int](Read-PpmToken)
if ($max -ne 255) { throw 'Only 8-bit PPM files are supported.' }
$cursor++  # single whitespace byte after maxval
$src = New-Object System.Drawing.Bitmap $w, $h
for ($y = 0; $y -lt $h; $y++) {
    for ($x = 0; $x -lt $w; $x++) {
        $o = $cursor + 3 * ($y * $w + $x)
        $src.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($raw[$o], $raw[$o + 1], $raw[$o + 2]))
    }
}
$dst = New-Object System.Drawing.Bitmap ($w * $Scale), ($h * $Scale)
for ($y = 0; $y -lt $h; $y++) {
    for ($x = 0; $x -lt $w; $x++) {
        $c = $src.GetPixel($x, $y)
        for ($dy = 0; $dy -lt $Scale; $dy++) {
            for ($dx = 0; $dx -lt $Scale; $dx++) {
                $dst.SetPixel($x * $Scale + $dx, $y * $Scale + $dy, $c)
            }
        }
    }
}
$full = [IO.Path]::GetFullPath($OutputPng)
$dst.Save($full, [System.Drawing.Imaging.ImageFormat]::Png)
$src.Dispose()
$dst.Dispose()
Write-Output "wrote $full ($($w * $Scale) x $($h * $Scale))"
