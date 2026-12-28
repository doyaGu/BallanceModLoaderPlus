# Run from an x86 MSVC developer shell against an isolated Player v0.4.0.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BallanceRoot,
    [Parameter(Mandatory)][string]$BuildBin,
    [Parameter(Mandatory)][string]$InstallDir,
    [Parameter(Mandatory)][string]$PreviousRelease,
    [Parameter(Mandatory)][string]$VirtoolsSdk,
    [Parameter(Mandatory)][string]$ArtifactsDirectory
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/BMLPlayerHarness.psm1" -Force
$work = [IO.Path]::GetFullPath($ArtifactsDirectory)
New-Item -ItemType Directory -Path $work | Out-Null
function Expand-PreviousPackage($Name, $Digest, $Folder) {
    $zip = Join-Path $PreviousRelease $Name
    if ((Get-FileHash -LiteralPath $zip).Hash -ne $Digest) {
        throw "Unexpected v0.3.14 package: $Name"
    }
    Expand-Archive -LiteralPath $zip -DestinationPath "$work/$Folder"
}
Expand-PreviousPackage 'BMLPlus-SDK-v0.3.14-Release.zip' 'bff9f8bc91841a692b48e644a2d3daa0858e5392b508709b1f21e3b23d7291a4' 'sdk'
Expand-PreviousPackage 'BMLPlus-Mods-v0.3.14.zip' 'f29265e4c811b6094560a862e0c84fd4536a914184069b38669c647c61c94cd5' 'mods'

# Build outside the source tree with only the previous SDK and import library.
Copy-Item -LiteralPath @("$PSScriptRoot/PublicAuthoringTest.cpp", "$PSScriptRoot/ExecuteBBTest.cpp", "$PSScriptRoot/PlayerProbe.cpp",
    "$PSScriptRoot/PlayerProbe.h", "$PSScriptRoot/PlayerProbeApi.h") -Destination $work
@'
cmake_minimum_required(VERSION 3.20)
project(PreviousConsumer LANGUAGES CXX)
find_package(BML REQUIRED CONFIG NO_DEFAULT_PATH PATHS "${CMAKE_CURRENT_SOURCE_DIR}/sdk/lib/cmake/BML")
bml_add_mod(PublicAuthoringTest PublicAuthoringTest.cpp PlayerProbe.cpp)
bml_add_mod(ExecuteBBTest ExecuteBBTest.cpp PlayerProbe.cpp)
'@ | Set-Content "$work/CMakeLists.txt"
cmake -S $work -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DVIRTOOLS_SDK_PATH=$VirtoolsSdk"
if ($LASTEXITCODE) { throw 'Previous SDK configuration failed.' }
cmake --build "$work/build"
if ($LASTEXITCODE) { throw 'Previous SDK build failed.' }

function Invoke-CompatibilityFlow($Name, $Probe, $Packages) {
    $plan = foreach ($file in (@("$BuildBin/PlayerFlowDriver.bmodp") + $Packages)) {
        @{Source = $file; Destination = "ModLoader\Mods\$(Split-Path -Leaf $file)"}
    }
    $run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll "$BuildBin/BMLPlus.dll" -Install $plan -ArtifactsDirectory "$work/$Name" -PlayerWidth 800 -PlayerHeight 600 -TimeoutSeconds 90
    $flow = Get-BMLPlayerFlowChecks -Run $run -Probes @($Probe)
    $checks = $flow.Checks
    foreach ($id in $Probe) {
        $checks["Passed_$id"] = $flow.Verdicts.Contains($id) -and $flow.Verdicts[$id].State -eq 'pass'
    }
    $checks['ReleasedHost'] = $run.ModLoaderLog.Contains('Loading Mod BallancePlayer[Ballance Player] v0.4.0.')
    if ($Name -eq 'previous') {
        $checks['ExecuteBB'] = $run.ModLoaderLog.Contains('ExecuteBB probe: status=pass reason=completed')
        $checks['PreviousBinary'] = $run.ModLoaderLog.Contains('Loading Mod DynamicFov[')
        $checks['Facades'] = $run.ModLoaderLog.Contains('Public authoring load: status=pass command=true data_share=true page=true')
        $checks['Command'] = $run.ModLoaderLog.Contains('Public authoring command: argument=direct')
        $checks['Unload'] = $run.ModLoaderLog.Contains('Public authoring unload: status=pass command=0 page=0')
    } else {
        $checks['AddedBall'] = $run.ModLoaderLog.Contains('Loading Mod BallSticky[')
        $checks['Gameplay'] = $run.ModLoaderLog.Contains('detail=dual-placement-and-stone')
    }
    $checks | ConvertTo-Json | Set-Content "$work/$Name/checks.json"
    $failed = @($checks.GetEnumerator() | Where-Object { -not $_.Value } | ForEach-Object Key)
    if ($failed.Count) { throw "$Name failed: $($failed -join ', ')" }
    Write-Host "$Name passed"
}
Invoke-CompatibilityFlow previous @('PublicAuthoringTest', 'ExecuteBBTest') @(
    "$work/build/ExecuteBBTest.bmodp", "$work/build/PublicAuthoringTest.bmodp", "$work/mods/ModLoader/Mods/DynamicFov.bmodp")
Invoke-CompatibilityFlow gameplay BallControlTest @(
    "$InstallDir/Mods/BallSticky.zip", "$BuildBin/BallControlTest.bmodp", "$InstallDir/Mods/DebugUtilities.bmodp", "$InstallDir/Mods/DualBallControl.bmodp")
