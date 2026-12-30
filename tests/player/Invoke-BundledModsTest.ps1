# Run against a disposable Win32 Player installation without existing trails.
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
if (Test-Path -LiteralPath $trails) { throw 'Use a test installation without a Trails directory.' }
if (Test-Path -LiteralPath "$ArtifactsDirectory/Trails") { throw 'Use a fresh artifacts directory.' }
New-Item -ItemType Directory -Force -Path $ArtifactsDirectory | Out-Null
$cfg = Join-Path $ArtifactsDirectory 'SpiritTrail.cfg'
"Misc {`n    B Enable 1`n}" | Set-Content -Encoding ascii $cfg
'[]' | Set-Content -Encoding ascii "$ArtifactsDirectory/SegmentRecords.json"
"Main {`n    K Transport 203`n}" | Set-Content -Encoding ascii "$ArtifactsDirectory/NewSpawn.cfg"
"Auxiliaries {`n    K PaperBall 205`n}" | Set-Content -Encoding ascii "$ArtifactsDirectory/DebugUtilities.cfg"
$plan = @(
    @{Source = "$ArtifactsDirectory/DebugUtilities.cfg"; Destination = 'ModLoader/Configs/DebugUtilities.cfg'}
    @{Source = "$ArtifactsDirectory/NewSpawn.cfg"; Destination = 'ModLoader/Configs/NewSpawn.cfg'}
    @{Source = $cfg; Destination = 'ModLoader/Configs/SpiritTrail.cfg'}
    @{Source = "$ArtifactsDirectory/SegmentRecords.json"; Destination = 'ModLoader/Configs/SegmentRecords.json'}
    @{Source = "$PSScriptRoot/BehaviorAcceptance.cfg"; Destination = 'ModLoader/Configs/BML.cfg'}
)
foreach ($name in 'PlayerFlowDriver.bmodp','BundledModsTest.bmodp') {
    $plan += @{Source = "$BuildBin/$name"; Destination = "ModLoader/Mods/$name"}
}
foreach ($name in 'BallSticky.zip','NewSpawn.bmodp','DebugUtilities.bmodp','MapScripts.bmodp',
                   'TravelMode.bmodp','Segment.bmodp','SpiritTrail.bmodp') {
    $plan += @{Source = "$InstallDir/Mods/$name"; Destination = "ModLoader/Mods/$name"}
}
$run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll "$BuildBin/BMLPlus.dll" -Install $plan `
    -ArtifactsDirectory $ArtifactsDirectory -PlayerWidth 800 -PlayerHeight 600 -TimeoutSeconds 90
$flow = Get-BMLPlayerFlowChecks -Run $run -Probes @('BundledModsTest')
$checks = $flow.Checks
$checks['Gameplay'] = $run.ModLoaderLog.Contains('detail=sticky-travel-trail-spawn-sector')
$checks['KnownSpawn'] = $run.ModLoaderLog.Contains('Set NSpawn Point to (sector 1,')
$checks['UnknownSpawn'] = $run.ModLoaderLog.Contains('Cannot save an NSpawn point for this ball type.')
$checks['Transport'] = $run.ModLoaderLog.Contains('NewSpawn Reset Ball')
$checks['Summon'] = [regex]::Matches($run.ModLoaderLog, 'Summoned a Paper Ball').Count -eq 1
$checks['StickyPatch'] = -not ($run.ModLoaderLog -match 'BallSticky/(WARN|ERROR)')
$checks['TrailReload'] = -not ($run.ModLoaderLog -match 'Ignoring invalid .* trail|Failed to save Spirit Trail')
$output = Join-Path (Resolve-Path -LiteralPath $ArtifactsDirectory).Path 'Trails'
if (!$run.ModLoaderLog.Contains('Goodbye!') -or !(Test-Path -LiteralPath $trails)) {
    throw 'Player did not finish recording and shutting down.'
}
# The installation had no trails on entry. Keep the newly generated test recordings.
$source = Get-Item -LiteralPath $trails
if (!$source.PSIsContainer -or $source.LinkType -or $source.FullName -ne [IO.Path]::GetFullPath($trails) -or
    (Test-Path -LiteralPath $output)) { throw 'Unexpected test recording location.' }
Move-Item -LiteralPath $source.FullName -Destination $output
$records = @(Get-ChildItem -LiteralPath $output -Recurse -Filter '*.rec' -File)
$checks['Records'] = $records.Count -eq 2 -and ($records.Name -contains 'hs1.rec') -and ($records.Name -contains 'sr1.rec')
foreach ($record in $records) {
    $file = [IO.File]::OpenRead($record.FullName)
    try {
        $header = [byte[]]::new(4)
        $file.ReadExactly($header)
        $z = [IO.Compression.ZLibStream]::new($file, [IO.Compression.CompressionMode]::Decompress)
        $data = [IO.MemoryStream]::new()
        $z.CopyTo($data)
        $z.Dispose()
        $bytes = $data.ToArray()
        $data.Dispose()
        $frames = [BitConverter]::ToInt32($bytes, 8)
        $changes = [BitConverter]::ToInt32($bytes, 12)
        $checks[$record.Name] = $record.Directory.Name -cmatch '^[a-f0-9]{32}$' -and
            $frames -gt 0 -and $changes -gt 0 -and $bytes.Length -eq [BitConverter]::ToInt32($header, 0) -and
            $bytes.Length -eq (16 + 28 * $frames + 8 * $changes)
    } finally { $file.Dispose() }
}
$checks | ConvertTo-Json | Set-Content "$ArtifactsDirectory/checks.json"
$failed = @($checks.GetEnumerator() | Where-Object { -not $_.Value } | ForEach-Object Key)
if ($failed.Count) { throw "Bundled Mods failed: $($failed -join ', ')" }
Write-Host 'Bundled Mods passed'
