# Lets a computer voice sing a lyric file, each line at its own time.
# Usage: sing_chart.ps1 <chart.json> <output folder> [voice]
# Writes chart.txt (for karaoke_test) and chart.wav
param([string]$Chart, [string]$Out, [string]$Voice = 'Microsoft Zira Desktop')
Add-Type -AssemblyName System.Speech
$inv = [Globalization.CultureInfo]::InvariantCulture
$format = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, 'Sixteen', 'Mono')
$json = [IO.File]::ReadAllText($Chart) | ConvertFrom-Json

function Get-Speech([string]$text, [int]$rate) {
    $s = New-Object System.Speech.Synthesis.SpeechSynthesizer
    $s.SelectVoice($Voice); $s.Rate = $rate
    $m = New-Object IO.MemoryStream
    $s.SetOutputToAudioStream($m, $format); $s.Speak($text); $s.Dispose()
    $bytes = $m.ToArray()
    $samples = New-Object 'int16[]' ($bytes.Length / 2)
    [Buffer]::BlockCopy($bytes, 0, $samples, 0, $samples.Length * 2)
    # Without the silence around it.
    $a = 0; while ($a -lt $samples.Length -and [Math]::Abs([int]$samples[$a]) -lt 300) { $a++ }
    $b = $samples.Length - 1; while ($b -gt $a -and [Math]::Abs([int]$samples[$b]) -lt 300) { $b-- }
    if ($b -le $a) { return ,(New-Object 'int16[]' 0) }
    return ,([int16[]]$samples[$a..$b])
}

$rows = @(); $parts = @(); $l = 0
foreach ($line in $json.lines) {
    $words = @($line)
    foreach ($w in $words) { $rows += [string]::Format($inv, "{0} {1} {2:F3} {3:F3}", $l, $w[0], $w[1], $w[2]) }
    # Pauses inside a line are pauses for the singer too.
    $chunks = @(); $chunk = @()
    foreach ($w in $words) {
        # A word that is held for long is sung on its own.
        if ($chunk.Count -and ([double]$w[1] - [double]$chunk[-1][2] -gt 0.25 -or [double]$chunk[-1][2] - [double]$chunk[-1][1] -gt 0.75)) { $chunks += ,$chunk; $chunk = @() }
        $chunk += ,$w
    }
    $chunks += ,$chunk
    foreach ($chunk in $chunks) {
    $text = ($chunk | ForEach-Object { $_[0] }) -join ' '
    $start = [double]$chunk[0][1]; $want = [double]$chunk[-1][2] - $start
    # The speaking speed that fits the line best.
    $best = $null
    foreach ($rate in -8, -5, -3, -1, 1, 3, 5, 8) {
        $speech = Get-Speech $text $rate
        $miss = [Math]::Abs($speech.Length / 16000 - $want)
        if ($null -eq $best -or $miss -lt $best.Miss) { $best = @{ Miss = $miss; Speech = $speech } }
    }
    $parts += @{ At = [int]($start * 16000); Speech = $best.Speech }
    }
    $l++
}
$total = ($parts | ForEach-Object { $_.At + $_.Speech.Length } | Measure-Object -Maximum).Maximum
$mix = New-Object 'int16[]' $total
foreach ($p in $parts) { [Array]::Copy($p.Speech, 0, $mix, $p.At, $p.Speech.Length) }
$data = New-Object byte[] ($total * 2); [Buffer]::BlockCopy($mix, 0, $data, 0, $data.Length)
$f = New-Object IO.BinaryWriter([IO.File]::Create("$Out\chart.wav"))
$f.Write([Text.Encoding]::ASCII.GetBytes('RIFF')); $f.Write([int](36 + $data.Length)); $f.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt '))
$f.Write([int]16); $f.Write([int16]1); $f.Write([int16]1); $f.Write([int]16000); $f.Write([int]32000); $f.Write([int16]2); $f.Write([int16]16)
$f.Write([Text.Encoding]::ASCII.GetBytes('data')); $f.Write([int]$data.Length); $f.Write($data); $f.Close()
[IO.File]::WriteAllLines("$Out\chart.txt", $rows)
"{0} lines, {1} words, {2:N1}s" -f $l, $rows.Count, ($total / 16000)
