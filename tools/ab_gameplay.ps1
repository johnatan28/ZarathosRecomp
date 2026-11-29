# A/B of two runner builds in the first level: alternates A, B, A, B ... with the same scripted
# input (menu -> difficulty -> skip the intro video -> level) and reports the game frames per
# second (DISPFB flips, PS2X_SCHED_STATS) of the gameplay windows of each run. Alternating keeps
# the machine's thermal state from favouring one side.
# -EnvA / -EnvB: environment variables for one side only, "NAME=VALUE;NAME2=VALUE2" (e.g. the same
# executable with -EnvB "PS2X_GS_LANES=6"). A run whose windows are all 0 fps (hung at boot) is
# shown but left out of the mean.
param(
    [Parameter(Mandatory = $true)][string]$ExeA,
    [Parameter(Mandatory = $true)][string]$ExeB,
    [int]$Rounds = 2,
    [string]$Tag = "ab",
    [string]$EnvA = "",
    [string]$EnvB = "",
    [string]$WorkDir = (Join-Path $PSScriptRoot "..\build\runs")
)
$script = Join-Path $PSScriptRoot "time_to_menu.ps1"
$env:PS2X_SCHED_STATS = "1"
$env:PS2X_PAD_SCRIPT = "32:DOWN,35:DOWN,38:UP,41:UP,44:CROSS,50:CROSS,88:START,92:CROSS,96:START"
function Get-EnvPairs([string]$spec) {
    $spec.Split(";") | Where-Object { $_ -match "=" } | ForEach-Object {
        $k, $v = $_.Split("=", 2)
        [pscustomobject]@{ Name = $k.Trim(); Value = $v }
    }
}
$results = @()
for ($r = 1; $r -le $Rounds; $r++) {
    foreach ($side in "A", "B") {
        $exe = if ($side -eq "A") { $ExeA } else { $ExeB }
        $pairs = @(Get-EnvPairs $(if ($side -eq "A") { $EnvA } else { $EnvB }))
        foreach ($p in $pairs) { Set-Item -Path "Env:$($p.Name)" -Value $p.Value }
        $runTag = "${Tag}_${side}$r"
        & $script -Tag $runTag -TimeoutSeconds 240 -ExtraSeconds 128 -Exe $exe -WorkDir $WorkDir | Out-Null
        foreach ($p in $pairs) { Remove-Item -Path "Env:$($p.Name)" -ErrorAction SilentlyContinue }
        # gameplay windows: the last 6 five-second windows (the level is reached at ~110 s)
        $flips = Select-String -Path (Join-Path $WorkDir "$runTag.err.txt") -Pattern "flips/s=([0-9.]+)" |
            Select-Object -Last 6 | ForEach-Object { [double]$_.Matches[0].Groups[1].Value }
        $avg = if ($flips) { ($flips | Measure-Object -Average).Average } else { 0 }
        $hung = -not ($flips | Where-Object { $_ -gt 0 })
        $results += [pscustomobject]@{ Run = $runTag; Side = $side; Windows = ($flips -join " "); Average = [math]::Round($avg, 2); Hung = $hung }
    }
}
Remove-Item Env:PS2X_SCHED_STATS, Env:PS2X_PAD_SCRIPT -ErrorAction SilentlyContinue
$results | Format-Table -AutoSize | Out-String -Width 160
foreach ($side in "A", "B") {
    $ok = @($results | Where-Object { $_.Side -eq $side -and -not $_.Hung })
    $avg = if ($ok.Count) { ($ok | Measure-Object Average -Average).Average } else { 0 }
    $hungCount = @($results | Where-Object { $_.Side -eq $side -and $_.Hung }).Count
    "$side mean fps: $([math]::Round($avg, 2))" + $(if ($hungCount) { " ($hungCount run(s) hung at boot, left out)" } else { "" })
}
