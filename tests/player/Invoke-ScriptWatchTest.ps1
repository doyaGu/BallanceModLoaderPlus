# Run against an isolated Player installation. Keep ScriptLibs present even with no consumers.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BallanceRoot,
    [Parameter(Mandatory)][string]$BuildBin,
    [Parameter(Mandatory)][string]$AngelScriptDll,
    [Parameter(Mandatory)][string]$ArtifactsDirectory,
    [ValidateSet('Empty', 'Manual', 'Mixed', 'Auto', 'Race', 'Same', 'Established', 'Repair', 'Lock', 'LockToggle', 'LockDrop')]
    [string[]]$Cases = @('Empty', 'Manual', 'Mixed', 'Auto', 'Race', 'Same', 'Established', 'Repair', 'Lock', 'LockToggle', 'LockDrop')
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\..\scripts\lib\BMLProject.psm1') -Force
Import-Module (Join-Path $PSScriptRoot 'BMLPlayerHarness.psm1') -Force

$fixtures = (New-Item -ItemType Directory -Force "$ArtifactsDirectory/fixtures").FullName
$entry = @'
[bml.mod id="bml.watch" name="Watch" version="1.0.0" author="BML" bml="0.3.14" reload="auto"]
class Watch {
    void OnLoad(const BML::ModContext &in ctx) { ctx.ExecuteCommand("watch_sample " + Sample()); }
}
'@
$consumer = '#include "/bml/libs/bml.watch.test@1.0.0/api.as"' + "`n" + $entry
Set-Content "$fixtures/consumer.as" $consumer -Encoding ascii
$manualEntry = $consumer.Replace('"auto"', '"manual"').Replace('id="bml.watch"', 'id="bml.watch.manual"')
Set-Content "$fixtures/manual.as" $manualEntry -Encoding ascii
Set-Content "$fixtures/standalone.as" ($entry + "`n" + 'string Sample() { return "standalone"; }') -Encoding ascii
Set-Content "$fixtures/api.as" 'string Sample() { return "library1"; }' -Encoding ascii
Set-Content "$fixtures/next.as" 'string Sample() { return "library2"; }' -Encoding ascii
Set-Content "$fixtures/final.as" 'string Sample() { return "library3"; }' -Encoding ascii
Set-Content "$fixtures/invalid.as" 'string Sample() { bad syntax }' -Encoding ascii

foreach ($case in $Cases) {
    $install = @(
        @{ Source = "$BuildBin/PlayerFlowDriver.bmodp"; Destination = 'ModLoader/Mods/PlayerFlowDriver.bmodp' }
        @{ Source = "$BuildBin/ScriptWatchTest.bmodp"; Destination = 'ModLoader/Mods/ScriptWatchTest.bmodp' }
        @{ Source = $AngelScriptDll; Destination = 'BuildingBlocks/AngelScript.dll' }
        @{ Source = "$fixtures/api.as"; Destination = 'ModLoader/ScriptLibs/bml.watch.test/1.0.0/api.as' }
    )
    $manual = [int]($case -in 'Manual', 'Mixed')
    $auto = [int]($case -notin 'Empty', 'Manual')
    $edit = $auto -and !$manual
    if ($manual) {
        $install += @{ Source = "$fixtures/manual.as"; Destination = 'ModLoader/Mods/Manual/main.mod.as' }
    }
    if ($auto) {
        $install += @{ Source = "$fixtures/standalone.as"; Destination = 'ModLoader/Mods/Watch/main.mod.as' }
    }
    $envVars = @{ BML_TEST_WATCH_FIXTURES = ''; BML_TEST_WATCH_CASE = $case }
    if ($edit) { $envVars.BML_TEST_WATCH_FIXTURES = $fixtures }
    $run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll "$BuildBin/BMLPlus.dll" `
        -Install $install -Environment $envVars -ArtifactsDirectory "$ArtifactsDirectory/$case" `
        -PlayerWidth 800 -PlayerHeight 600 -TimeoutSeconds 60
    $checks = (Get-BMLPlayerFlowChecks -Run $run -Probes @('ScriptWatchTest')).Checks
    # The directory Mod needs its parent and itself. Only an auto consumer adds ScriptLibs.
    $expected = if ($case -eq 'LockDrop') { 2, 0, 2, 2, 2 }
                elseif ($case -in 'Lock', 'LockToggle') { 2, 0, 2, 2, 3, 2 }
                elseif ($edit) { 2, 0, 2, 3, 3, 2 }
                elseif ($auto) { 2, 0, 2 }
                else { 0, 0, 0 }
    $mods = $manual + $auto
    for ($i = 0; $i -lt $expected.Count; ++$i) {
        $mode = if ($i -eq 1) { 'off' } else { 'on' }
        $libs = [int]($manual -or $i -eq 3 -or ($i -eq 4 -and $case -ne 'LockDrop'))
        $checks["Sample$i"] = $run.ModLoaderLog -match (
            "Watch sample ${i}: script hot reload: mods=$mods auto=$auto .*sourceLibs=$libs " +
            "automatic=$mode watches=$($expected[$i]) .*loaded=$mods failed=0")
    }
    if ($edit) {
        $loads = [regex]::Matches($run.ModLoaderLog, 'Execute Command: watch_sample (\w+)')
        $sequence = ($loads | ForEach-Object { $_.Groups[1].Value }) -join ','
        $checks['LoadSequence'] = if ($case -eq 'LockDrop') { $sequence -eq 'standalone,library1,standalone' }
                                  else { $sequence -eq 'standalone,library1,library2,library3,standalone' }
        $failures = [regex]::Matches($run.ModLoaderLog, 'Script mod bml.watch hot reload failed:')
        $checks['ReloadFailures'] = $failures.Count -eq [int]($case -eq 'Repair')
    }
    if ($case -eq 'LockToggle') {
        $checks['Stopped'] = $run.ModLoaderLog -match 'Watch sample 4: .*automatic=off watches=0 '
    }
    $failed = @($checks.Keys | Where-Object { -not $checks[$_] })
    if ($failed.Count) { throw "$case failed: $($failed -join ', ') ($($run.Trace))" }
    Write-Output "$case passed"
}
