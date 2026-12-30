# Makes the test singers with the voices that come with Windows.
# Usage: make_voices.ps1 <output folder>
param([string]$Out)
Add-Type -AssemblyName System.Speech
$culture = [Globalization.CultureInfo]::InvariantCulture
$format = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, 'Sixteen', 'Mono')

# Made-up lyrics, only for testing.
$right = @(
    'jumping over spikes on a sunny day',
    'flying my little ship so far away',
    'nobody told me this would be so tough',
    'ninety eight percent is never enough'
)
$wrong = @(
    'the weather report said it might rain tomorrow',
    'please remember to bring your green umbrella',
    'my cat is sleeping under the kitchen table',
    'i would like a large pizza with mushrooms'
)

function New-Singer($name, $voice, $lines, $rate, [switch]$Melody) {
    $s = New-Object System.Speech.Synthesis.SpeechSynthesizer
    $s.SelectVoice($voice)
    $notes = '+0%', '+20%', '+35%', '+20%', '-15%', '+10%', '+45%', '-10%'
    $n = 0
    $body = ($lines | ForEach-Object {
        $words = $_ -split ' ' | ForEach-Object {
            if ($Melody) { "<prosody pitch='$($notes[$script:n++ % $notes.Count])'>$_</prosody>" } else { $_ }
        }
        ($words -join ' ') + " <break time='250ms'/>"
    }) -join ' '
    if (!$Melody) { $body = $body }
    $ssml = "<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='en-US'><prosody rate='$rate'>$body</prosody></speak>"
    $times = New-Object Collections.ArrayList
    $script:times = $times
    $handler = [EventHandler[System.Speech.Synthesis.SpeakProgressEventArgs]] { param($a, $e) [void]$script:times.Add(@($e.Text, $e.AudioPosition.TotalSeconds)) }
    $s.add_SpeakProgress($handler)
    $s.SetOutputToWaveFile("$Out\$name.wav", $format)
    $s.SpeakSsml($ssml)
    $s.Dispose()

    $length = ((Get-Item "$Out\$name.wav").Length - 44) / 32000
    $rows = @(); $i = 0
    for ($l = 0; $l -lt $lines.Count; $l++) {
        foreach ($word in $lines[$l] -split ' ') {
            $start = $times[$i][1]
            $end = if ($i + 1 -lt $times.Count) { [Math]::Min($times[$i + 1][1], $start + 0.6) } else { [Math]::Min($length, $start + 0.6) }
            $rows += [string]::Format($culture, "{0} {1} {2:F3} {3:F3}", $l, $word, $start, $end)
            $i++
        }
    }
    [IO.File]::WriteAllLines("$Out\$name.txt", $rows)
    "{0}: {1:N1}s, {2} words timed, {3} expected" -f $name, $length, $times.Count, $rows.Count
}

$david = 'Microsoft David Desktop'
$zira = 'Microsoft Zira Desktop'
New-Singer 'plain_david' $david $right 'medium'
New-Singer 'plain_zira' $zira $right 'medium'
New-Singer 'melody_david' $david $right 'slow' -Melody
New-Singer 'melody_zira' $zira $right 'slow' -Melody
New-Singer 'wrong_david' $david $wrong 'medium'
New-Singer 'half_zira' $zira @($right[0], $wrong[1], $right[2], $wrong[3]) 'medium'
# A long song without real pauses.
New-Singer 'long_david' $david ($right + $right + $right) 'medium'
