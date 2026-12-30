# Only run on a disposable Player installation with no existing trails.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BallanceRoot,
    [Parameter(Mandatory)][string]$BuildBin,
    [Parameter(Mandatory)][string]$InstallDir,
    [Parameter(Mandatory)][string]$ArtifactsDirectory
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/BMLPlayerHarness.psm1" -Force
$BallanceRoot = (Resolve-Path -LiteralPath $BallanceRoot).Path
$trails = Join-Path $BallanceRoot 'ModLoader/Trails'
if (Test-Path -LiteralPath $ArtifactsDirectory) { throw 'Use a fresh artifacts directory.' }
$root = (New-Item -ItemType Directory -Path $ArtifactsDirectory).FullName

# Reuse the real Level 01 poses and directory from Reset. Only the first ball
# index differs between the two fixtures. Both scores beat the test run.
function New-TrailFixture($Source, $Output, [int]$Ball) {
    $raw = [IO.File]::ReadAllBytes($Source)
    $stream = [IO.MemoryStream]::new($raw)
    $stream.Position = 4
    $z = [IO.Compression.ZLibStream]::new($stream, [IO.Compression.CompressionMode]::Decompress)
    $data = [byte[]]::new([BitConverter]::ToInt32($raw, 0))
    try { $z.ReadExactly($data) } finally { $z.Dispose() }
    $frames = [BitConverter]::ToInt32($data, 8)
    if ($frames -lt 1 -or [BitConverter]::ToInt32($data, 12) -lt 1) { throw 'Empty trail' }
    [BitConverter]::GetBytes(10000).CopyTo($data, 0)
    [BitConverter]::GetBytes([float]0.01).CopyTo($data, 4)
    [BitConverter]::GetBytes($Ball).CopyTo($data, 20 + 28 * $frames)
    $file = [IO.File]::Create($Output)
    try {
        $file.Write($raw, 0, 4)
        $z = [IO.Compression.ZLibStream]::new($file, [IO.Compression.CompressionLevel]::Optimal)
        try { $z.Write($data) } finally { $z.Dispose() }
    } finally { $file.Dispose() }
}

$results = [ordered]@{}
foreach ($case in 'Reset','BallOff','Standard','Custom','Record','ToggleRecording','CheatOn','CheatOff') {
    if (Test-Path -LiteralPath $trails) { throw 'Use a test installation without a Trails directory.' }
    $dir = (New-Item -ItemType Directory -Path "$root/$case").FullName
    $mod = switch -Regex ($case) {
        'Record' { 'NewSpawn' }
        'Cheat' { 'DebugUtilities' }
        default { 'SpiritTrail' }
    }
    $config = switch ($mod) {
        'SpiritTrail' { "Misc {`n B Enable 1`n B DeathReset 1`n}" }
        'NewSpawn' { "Main {`n B Spirit_Record $([int]($case -eq 'Record'))`n}" }
        'DebugUtilities' { "Debug {`n K TurnStone 25`n}" }
    }
    $config | Set-Content -Encoding ascii "$dir/$mod.cfg"
    $plan = @(
        @{Source="$dir/$mod.cfg"; Destination="ModLoader/Configs/$mod.cfg"}
        @{Source="$InstallDir/Mods/$mod.bmodp"; Destination="ModLoader/Mods/$mod.bmodp"}
        @{Source="$BuildBin/PlayerFlowDriver.bmodp"; Destination="ModLoader/Mods/PlayerFlowDriver.bmodp"}
        @{Source="$BuildBin/BundledRegressionTest.bmodp"; Destination="ModLoader/Mods/BundledRegressionTest.bmodp"}
    )
    $seeded = $case -in 'Standard','Custom'
    if ($seeded) {
        $seed = (New-Item -ItemType Directory -Path "$trails/$map").FullName
        New-TrailFixture "$root/Reset/Trails/$map/hs1.rec" "$dir/seed.rec" $(if ($case -eq 'Custom') {3} else {1})
        foreach ($name in 'hs1.rec','sr1.rec') { Copy-Item "$dir/seed.rec" "$seed/$name" }
    }
    $run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll "$BuildBin/BMLPlus.dll" -Install $plan `
        -ArtifactsDirectory $dir -PlayerWidth 800 -PlayerHeight 600 -TimeoutSeconds 60 -Environment @{BML_BUNDLED_CASE=$case}
    $checks = (Get-BMLPlayerFlowChecks -Run $run -Probes @('BundledRegressionTest')).Checks
    $log = $run.ModLoaderLog
    if ($mod -eq 'SpiritTrail') {
        $src = Get-Item -LiteralPath $trails
        if ($src.LinkType -or $src.FullName -ne [IO.Path]::GetFullPath($trails) -or
            (Test-Path "$dir/Trails") -or !$log.Contains('Goodbye!')) { throw 'Unexpected trail location or shutdown' }
        Move-Item -LiteralPath $src.FullName -Destination "$dir/Trails"
        $files = @(Get-ChildItem -LiteralPath "$dir/Trails" -Recurse -File)
        $checks['Pair'] = $files.Count -eq 2 -and $files.Name -contains 'hs1.rec' -and $files.Name -contains 'sr1.rec'
        if ($case -eq 'Reset') {
            $map = $files[0].Directory.Name
            if ($map -cnotmatch '^[a-f0-9]{32}$') { throw 'Invalid map ID' }
        }
        if ($seeded) {
            $warnings = [regex]::Matches($log, 'Ignoring invalid .* trail').Count
            $checks['PlaybackValidation'] = if ($case -eq 'Custom') { $warnings -ge 2 } else { $warnings -eq 0 }
            foreach ($f in $files) { $checks[$f.Name] = (Get-FileHash $f.FullName).Hash -eq (Get-FileHash "$dir/seed.rec").Hash }
        }
    } elseif ($mod -eq 'NewSpawn') {
        $checks['TransportTwice'] = [regex]::Matches($log, 'NewSpawn Reset Ball').Count -eq 2
        $checks['Saved'] = $log.Contains('record is updated.') -eq ($case -eq 'Record')
        $checks['NoRecord'] = $log.Contains('Please use transport shortcut key') -eq ($case -eq 'ToggleRecording')
    } else {
        $checks['NavigationRestored'] = $log -match '(?s)On Message BallNavInactive.*On Message BallNavActive'
        $checks['Transformed'] = $log.Contains('Set to Stone Ball') -eq ($case -eq 'CheatOn')
    }
    $checks | ConvertTo-Json | Set-Content "$dir/checks.json"
    $results[$case] = $checks.Values -notcontains $false
    Write-Host "$case $($results[$case])"
}
$results | ConvertTo-Json | Set-Content "$root/results.json"
if ($results.Values -contains $false) { throw 'Bundled Mod regression failed' }
