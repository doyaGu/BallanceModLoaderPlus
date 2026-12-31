# Only run on a disposable Player installation with no existing trails.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BallanceRoot,
    [Parameter(Mandatory)][string]$BuildBin,
    [Parameter(Mandatory)][string]$InstallDir,
    [Parameter(Mandatory)][string]$ArtifactsDirectory
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/BMLPlayerHarness.psm1" -Force
$BallanceRoot = (Resolve-Path -LiteralPath $BallanceRoot).Path
$trails = Join-Path $BallanceRoot 'ModLoader/Trails'
if (Test-Path -LiteralPath $ArtifactsDirectory) { throw 'Use a fresh artifacts directory.' }
$root = (New-Item -ItemType Directory -Path $ArtifactsDirectory).FullName

function Read-TrailBytes($Source) {
    $raw = [IO.File]::ReadAllBytes($Source)
    $stream = [IO.MemoryStream]::new($raw)
    $stream.Position = 4
    $z = [IO.Compression.ZLibStream]::new($stream, [IO.Compression.CompressionMode]::Decompress)
    $data = [byte[]]::new([BitConverter]::ToInt32($raw, 0))
    try { $z.ReadExactly($data) } finally { $z.Dispose() }
    $frames = [BitConverter]::ToInt32($data, 8)
    if ($frames -lt 1 -or [BitConverter]::ToInt32($data, 12) -lt 1) { throw 'Empty trail' }
    return ,$data
}

# Reuse the real Level 01 poses and directory from Reset.
function New-TrailFixture($Source, $Output, [int]$Ball, [int]$HS = 10000, [float]$SR = 0.01) {
    $data = Read-TrailBytes $Source
    $frames = [BitConverter]::ToInt32($data, 8)
    [BitConverter]::GetBytes($HS).CopyTo($data, 0)
    [BitConverter]::GetBytes($SR).CopyTo($data, 4)
    [BitConverter]::GetBytes($Ball).CopyTo($data, 20 + 28 * $frames)
    $file = [IO.File]::Create($Output)
    try {
        $file.Write([BitConverter]::GetBytes($data.Length), 0, 4)
        $z = [IO.Compression.ZLibStream]::new($file, [IO.Compression.CompressionLevel]::Optimal)
        try { $z.Write($data) } finally { $z.Dispose() }
    } finally { $file.Dispose() }
}

$results = [ordered]@{}
foreach ($case in 'Reset','BallOff','Standard','Custom','Weak','Updated','Appeared','LockHeld','LockIdle','LockReleased','LockNonempty',
                  'Checkpoint','CheckpointDeath',
                  'Record','ToggleRecording','Ghost','GhostToggle','GhostCheat','CheatOn','CheatOff','NavControl','NavCancel',
                  'TransportBefore','TransportNormal','TransportAfter','TransportSectorNormal','TransportSectorCancelled',
                  'TransportSectorFinishControl','TransportSectorFinish','TransportSectorFinishOffControl','TransportSectorFinishOff',
                  'TransportSectorDeathControl','TransportSectorDeath','TransportSectorDeathOffControl','TransportSectorDeathOff') {
    if (Test-Path -LiteralPath $trails) { throw 'Use a test installation without a Trails directory.' }
    $dir = (New-Item -ItemType Directory -Path "$root/$case").FullName
    $mod = switch -Regex ($case) {
        'Record|^Ghost|^Transport' { 'NewSpawn' }
        '^Cheat|^Nav' { 'DebugUtilities' }
        default { 'SpiritTrail' }
    }
    $config = switch ($mod) {
        'SpiritTrail' { "Misc {`n B Enable 1`n B DeathReset 1`n}" }
        'NewSpawn' { "Main {`n B Spirit_Record $([int]($case -ne 'ToggleRecording'))`n}" }
        'DebugUtilities' { "Debug {`n K TurnStone 25`n}" }
    }
    $config | Set-Content -Encoding ascii "$dir/$mod.cfg"
    $plan = @(
        @{Source="$dir/$mod.cfg"; Destination="ModLoader/Configs/$mod.cfg"}
        @{Source="$InstallDir/Mods/$mod.bmodp"; Destination="ModLoader/Mods/$mod.bmodp"}
        @{Source="$BuildBin/PlayerFlowDriver.bmodp"; Destination="ModLoader/Mods/PlayerFlowDriver.bmodp"}
        @{Source="$BuildBin/BundledRegressionTest.bmodp"; Destination="ModLoader/Mods/BundledRegressionTest.bmodp"}
    )
    if ($case -like 'Transport*') {
        "Debug {`n K TurnStone 25`n}" | Set-Content -Encoding ascii "$dir/DebugUtilities.cfg"
        $plan += @(
            @{Source="$dir/DebugUtilities.cfg"; Destination="ModLoader/Configs/DebugUtilities.cfg"}
            @{Source="$InstallDir/Mods/DebugUtilities.bmodp"; Destination="ModLoader/Mods/DebugUtilities.bmodp"}
        )
    }
    $environment = @{BML_BUNDLED_CASE=$case}
    $lockCase = $case -like 'Lock*'
    $seeded = $lockCase -or $case -in 'Standard','Custom','Weak','Updated','Appeared'
    if ($seeded) {
        $seed = (New-Item -ItemType Directory -Path "$trails/$map").FullName
        $source = "$root/Reset/Trails/$map/hs1.rec"
        New-TrailFixture $source "$dir/best.rec" $(if ($case -eq 'Custom') {3} else {1})
        $initial = "$dir/best.rec"
        if ($lockCase -or $case -in 'Weak','Updated') {
            $initial = "$dir/weak.rec"
            New-TrailFixture $source $initial 1 -10000 999999
        }
        if ($case -ne 'Appeared') {
            foreach ($name in 'hs1.rec','sr1.rec') { Copy-Item $initial "$seed/$name" }
        }
        $environment.BML_TRAIL_TARGET = $seed
        $environment.BML_TRAIL_BEST = "$dir/best.rec"
    }
    $held = $null
    try {
        if ($lockCase) {
            $lock = "$seed/sr1.rec.lock"
            switch ($case) {
                'LockIdle' { [IO.File]::Create($lock).Dispose() }
                'LockNonempty' { [IO.File]::WriteAllText($lock, 'keep') }
                default {
                    $held = [IO.FileStream]::new($lock, 'CreateNew', 'ReadWrite', 'None', 4096, [IO.FileOptions]::DeleteOnClose)
                    if ($case -eq 'LockReleased') { $held.Dispose() }
                }
            }
        }
        $run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll "$BuildBin/BMLPlus.dll" -Install $plan `
            -ArtifactsDirectory $dir -PlayerWidth 800 -PlayerHeight 600 -TimeoutSeconds 60 -Environment $environment
    } finally {
        if ($held) { $held.Dispose() }
    }
    $checks = (Get-BMLPlayerFlowChecks -Run $run -Probes @('BundledRegressionTest')).Checks
    $log = $run.ModLoaderLog
    if ($mod -eq 'SpiritTrail') {
        $src = Get-Item -LiteralPath $trails
        if ($src.LinkType -or $src.FullName -ne [IO.Path]::GetFullPath($trails) -or
            (Test-Path "$dir/Trails") -or !$log.Contains('Goodbye!')) { throw 'Unexpected trail location or shutdown' }
        Move-Item -LiteralPath $src.FullName -Destination "$dir/Trails"
        $files = @(Get-ChildItem -LiteralPath "$dir/Trails" -Recurse -File)
        if ($lockCase) {
            $blocked = $case -in 'LockHeld','LockNonempty'
            $checks['SaveWarning'] = [regex]::Matches($log, 'Failed to save Spirit Trail recording').Count -eq [int]$blocked
            if ($case -eq 'LockNonempty') {
                $checks['Untouched'] = [IO.File]::ReadAllText("$dir/Trails/$map/sr1.rec.lock") -ceq 'keep'
                $files = @($files | Where-Object Name -ne 'sr1.rec.lock')
            }
        }
        $sector = if ($case -like 'Checkpoint*') { 2 } else { 1 }
        $checks['Pair'] = $files.Count -eq 2 -and $files.Name -contains "hs$sector.rec" -and $files.Name -contains "sr$sector.rec"
        if ($case -eq 'Reset') {
            $map = $files[0].Directory.Name
            if ($map -cnotmatch '^[a-f0-9]{32}$') { throw 'Invalid map ID' }
        }
        if ($seeded) {
            $warnings = [regex]::Matches($log, 'Ignoring invalid .* trail').Count
            $checks['PlaybackValidation'] = if ($case -eq 'Custom') { $warnings -ge 2 } else { $warnings -eq 0 }
            foreach ($f in $files | Where-Object Extension -eq '.rec') {
                if ($lockCase -and $blocked -and $f.Name -eq 'sr1.rec') {
                    $checks['Protected'] = (Get-FileHash $f.FullName).Hash -eq (Get-FileHash $initial).Hash
                } elseif ($case -eq 'Weak' -or $lockCase) {
                    $data = Read-TrailBytes $f.FullName
                    $checks[$f.Name] = [BitConverter]::ToInt32($data, 0) -gt -10000 -and
                        [BitConverter]::ToSingle($data, 4) -lt 999999
                } else {
                    $checks[$f.Name] = (Get-FileHash $f.FullName).Hash -eq (Get-FileHash "$dir/best.rec").Hash
                }
            }
        }
    } elseif ($case -like 'TransportSector*') {
        $checks['ResetCount'] = [regex]::Matches($log, 'NewSpawn Reset Ball').Count -eq [int]($case -eq 'TransportSectorNormal')
        if ($case -match 'Finish|Death') {
            $eventName = if ($case -like '*Finish*') { 'LevelFinish' } else { 'BallOff' }
            $checks['GameEvent'] = $log.Contains("On Message $eventName")
            $checks['NoReactivation'] = $log -notmatch "(?s)On Message $eventName.*On Message BallNavActive"
        } else {
            # Changing ball, switching sector and requesting transport each cycle navigation once.
            $checks['NavigationCycles'] = [regex]::Matches($log, '(?s)On Message BallNavInactive.*?On Message BallNavActive').Count -eq 3
        }
    } elseif ($case -like 'Transport*') {
        $checks['ResetCount'] = [regex]::Matches($log, 'NewSpawn Reset Ball').Count -eq [int]($case -eq 'TransportNormal')
        # The first deactivation belongs to the initial wood-to-stone change.
        $checks['RequestCount'] = [regex]::Matches($log, 'On Message BallNavInactive').Count -eq (1 + [int]($case -ne 'TransportBefore'))
    } elseif ($mod -eq 'NewSpawn') {
        $checks['TransportTwice'] = [regex]::Matches($log, 'NewSpawn Reset Ball').Count -eq 2
        $checks['Saved'] = $log.Contains('record is updated.') -eq ($case -ne 'ToggleRecording')
        $checks['NoRecord'] = $log.Contains('Please use transport shortcut key') -eq ($case -eq 'ToggleRecording')
    } else {
        $checks['NavigationRestored'] = ($log -match '(?s)On Message BallNavInactive.*On Message BallNavActive') -eq ($case -notlike 'Nav*')
        $checks['Transformed'] = $log.Contains('Set to Stone Ball') -eq ($case -eq 'CheatOn')
    }
    $checks | ConvertTo-Json | Set-Content "$dir/checks.json"
    $results[$case] = $checks.Values -notcontains $false
    Write-Host "$case $($results[$case])"
}
$results | ConvertTo-Json | Set-Content "$root/results.json"
if ($results.Values -contains $false) { throw 'Bundled Mod regression failed' }
