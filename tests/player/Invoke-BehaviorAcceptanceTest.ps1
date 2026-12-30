# Runs the shipped Player flow with every Behavior probe installed. The probes
# cover runtime semantics, transport, native deletion, Patches, the published
# Graph and Hook APIs, and script hook retirement.
[CmdletBinding()]
param(
    [string]$BallanceRoot = $env:BML_BALLANCE_ROOT,

    [string]$BuildDll,

    [string]$DriverMod,

    [string]$RuntimeSemanticsMod,

    [string]$TransportMod,

    [string]$DeletionMod,

    [string]$PatchMod,

    [string]$FacadeMod,

    [string]$ScriptHookMod,

    [string]$FixtureDll,

    [string]$TransportFixture,

    [string]$ScriptMod,

    [ValidateSet('None', 'Default', 'Manual', 'Uninstall')]
    [string]$HookFault = 'None',

    [string]$AngelScriptDll = $env:BML_CKANGELSCRIPT_DLL,

    [string]$BmlConfig,

    [switch]$DisableAngelScript,

    [string]$ArtifactsDirectory,

    [ValidateRange(0, 16384)]
    [int]$PlayerWidth = 800,

    [ValidateRange(0, 16384)]
    [int]$PlayerHeight = 600,

    [ValidateRange(10, 600)]
    [int]$TimeoutSeconds = 120
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Import-Module (Join-Path $PSScriptRoot '..\..\scripts\lib\BMLProject.psm1') -Force
Import-Module (Join-Path $PSScriptRoot 'BMLPlayerHarness.psm1') -Force

if (-not $BallanceRoot) {
    throw 'Ballance root is required. Pass -BallanceRoot or set BML_BALLANCE_ROOT.'
}

$layout = Get-BMLProjectLayout
if (-not $BuildDll) {
    $BuildDll = Join-Path $layout.DefaultReleaseBin 'BMLPlus.dll'
}
$releaseBin = Split-Path -Parent ([System.IO.Path]::GetFullPath($BuildDll))
if (-not $DriverMod) {
    $DriverMod = Join-Path $releaseBin 'PlayerFlowDriver.bmodp'
}
if (-not $RuntimeSemanticsMod) {
    $RuntimeSemanticsMod = Join-Path $releaseBin 'BehaviorRuntimeSemanticsTest.bmodp'
}
if (-not $TransportMod) {
    $TransportMod = Join-Path $releaseBin 'BehaviorTransportTest.bmodp'
}
if (-not $DeletionMod) {
    $DeletionMod = Join-Path $releaseBin 'BehaviorDeletionTest.bmodp'
}
if (-not $PatchMod) {
    $PatchMod = Join-Path $releaseBin 'BehaviorPatchTest.bmodp'
}
if (-not (Test-Path -LiteralPath $PatchMod -PathType Leaf)) {
    throw 'Build BehaviorPatchTest before running Behavior acceptance.'
}
if (-not $FacadeMod) {
    $FacadeMod = Join-Path $releaseBin 'BehaviorFacadeTest.bmodp'
}
if (-not $ScriptHookMod) {
    $ScriptHookMod = Join-Path $releaseBin 'BehaviorScriptHookTest.bmodp'
}
if (-not $FixtureDll) {
    $FixtureDll = Join-Path $releaseBin 'BehaviorLifecycleFixture.dll'
}
if (-not $TransportFixture) {
    $TransportFixture = Join-Path $releaseBin 'BehaviorTransportFixture.dll'
}
$useDefaultScript = -not $ScriptMod
if ($useDefaultScript) {
    $ScriptMod = Join-Path $PSScriptRoot 'BehaviorLifecycleScript.mod.as'
}
if (-not $BmlConfig) {
    $BmlConfig = Join-Path $PSScriptRoot 'BehaviorAcceptance.cfg'
}
if (-not $ArtifactsDirectory) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $ArtifactsDirectory = Join-Path $layout.RepoRoot `
        "build-dev\player-behavior-acceptance-$timestamp"
}

# Compile the actual authoring examples in the same VM as the lifecycle probe.
if ($DisableAngelScript -and $HookFault -ne 'None') { throw 'Hook fault cases require AngelScript.' }
if (!$DisableAngelScript -and ($useDefaultScript -or $HookFault -ne 'None')) {
    $source = [IO.File]::ReadAllText($ScriptMod)
    if ($useDefaultScript) {
        foreach ($locale in @('en', 'zh-CN')) {
            $doc = [IO.File]::ReadAllText((Join-Path $layout.RepoRoot "docs/$locale/behavior-authoring.md"))
            $sample = [regex]::Match($doc, '(?s)\x60{3}angelscript\s+(.*?)\x60{3}')
            if (!$sample.Success) { throw "Missing $locale Behavior script example" }
            $source += "`nclass Example_$($locale.Replace('-', '_')) {`n$($sample.Groups[1].Value)`n}`n"
        }
    }
    if ($HookFault -ne 'None') {
        $marker = 'string faultMode = "None";'
        if (!$source.Contains($marker)) { throw 'Missing HookBlock fault selector.' }
        $source = $source.Replace($marker, $marker.Replace('None', $HookFault))
    }
    New-Item -ItemType Directory -Path $ArtifactsDirectory -Force | Out-Null
    $ScriptMod = Join-Path $ArtifactsDirectory "HookFault-$HookFault.mod.as"
    [IO.File]::WriteAllText($ScriptMod, $source, [Text.UTF8Encoding]::new($false))
}

$scriptModRelative = 'ModLoader\Mods\BehaviorLifecycleScript.mod.as'
$install = @(
    @{ Source = $DriverMod
       Destination = 'ModLoader\Mods\PlayerFlowDriver.bmodp' },
    @{ Source = $RuntimeSemanticsMod
       Destination = 'ModLoader\Mods\BehaviorRuntimeSemanticsTest.bmodp' },
    @{ Source = $TransportMod
       Destination = 'ModLoader\Mods\BehaviorTransportTest.bmodp' },
    @{ Source = $DeletionMod
       Destination = 'ModLoader\Mods\BehaviorDeletionTest.bmodp' },
    @{ Source = $PatchMod
       Destination = 'ModLoader\Mods\BehaviorPatchTest.bmodp' },
    @{ Source = $FacadeMod
       Destination = 'ModLoader\Mods\BehaviorFacadeTest.bmodp' },
    @{ Source = $ScriptHookMod
       Destination = 'ModLoader\Mods\BehaviorScriptHookTest.bmodp' },
    @{ Source = $FixtureDll
       Destination = 'BuildingBlocks\BehaviorLifecycleFixture.dll' },
    @{ Source = $TransportFixture
       Destination = 'BuildingBlocks\BehaviorTransportFixture.dll' },
    @{ Source = $BmlConfig
       Destination = 'ModLoader\Configs\BML.cfg' }
)
$remove = @()
if ($DisableAngelScript) {
    # This install has no AngelScript runtime, so the script Mod would only
    # produce a load failure. The script hook probe skips itself to match.
    $remove += $scriptModRelative
} else {
    $install += @{ Source = $ScriptMod; Destination = $scriptModRelative }
    if ($AngelScriptDll) {
        $install += @{
            Source = $AngelScriptDll
            Destination = 'BuildingBlocks\AngelScript.dll'
        }
    }
}

# The real Player must not load MSVC Debug CRT clients. Besides requiring a
# developer runtime that is absent from a retail installation, mixing Debug
# Mod binaries with the retail Player does not exercise the shipping ABI.
$nativeArtifacts = @($BuildDll) + @($install | ForEach-Object Source)
$debugArtifacts = @($nativeArtifacts | Where-Object {
    [System.IO.Path]::GetFullPath($_) -match '(?i)(^|[\\/])Debug([\\/]|$)'
})
if ($debugArtifacts.Count -gt 0) {
    throw "Behavior Player acceptance requires Release or RelWithDebInfo native artifacts; Debug artifact: $($debugArtifacts[0])"
}

$apiPath = Join-Path ([IO.Path]::GetFullPath($ArtifactsDirectory)) "api-$([guid]::NewGuid()).as"
$run = Invoke-BMLPlayerRun -BallanceRoot $BallanceRoot -LoaderDll $BuildDll `
    -Install $install -Remove $remove `
    -Environment @{
        BML_TEST_API_PATH = $apiPath
        BML_PLAYER_DISABLE_ANGELSCRIPT =
            $(if ($DisableAngelScript) { '1' } else { $null })
    } `
    -WindowCaptures ([ordered]@{
        'BehaviorPatch-baseline' = 'Behavior patch visual: stage=baseline '
        'BehaviorPatch-active' = 'Behavior patch visual: stage=active '
        'BehaviorPatch-restored' = 'Behavior patch visual: stage=restored '
        'BehaviorRuntime' = 'Behavior runtime visual: stage=active '
    }) `
    -ArtifactsDirectory $ArtifactsDirectory -PlayerWidth $PlayerWidth `
    -PlayerHeight $PlayerHeight -TimeoutSeconds $TimeoutSeconds

$log = $run.ModLoaderLog
$flow = Get-BMLPlayerFlowChecks -Run $run -Probes @(
    'BehaviorRuntimeSemanticsTest', 'BehaviorTransportTest',
    'BehaviorDeletionTest', 'BehaviorPatchTest', 'BehaviorFacadeTest', 'BehaviorScriptHookTest')
$checks = $flow.Checks
$checks['BehaviorDeletionCompleted'] = $flow.Verdicts.Contains('BehaviorDeletionTest') -and
    $flow.Verdicts['BehaviorDeletionTest'].State -eq 'pass' -and
    $flow.Verdicts['BehaviorDeletionTest'].Started -and
    $flow.Verdicts['BehaviorDeletionTest'].Detail -eq 'complete'

$runtimeSemantics = [regex]::Match($log,
    'Behavior runtime semantics: status=(?<status>pass|fail) ' +
    'lifecycle=(?<lifecycle>true|false) additive_edit=(?<additiveEdit>true|false) ' +
    'relations=(?<relations>true|false) physics_force=(?<physicsForce>true|false) ' +
    'hook_error=(?<hookError>true|false) message=(?<message>true|false) ' +
    'visual=(?<visual>true|false) detail=(?<detail>\S+)')
$scriptHook = [regex]::Match($log,
    'Behavior script hook: status=(?<status>pass|fail) reason=(?<reason>\S+) ' +
    'installed=(?<installed>true|false) frames=(?<frames>[0-9]+)')
$checks['RuntimeSemanticsFixture'] = $runtimeSemantics.Success -and
    $runtimeSemantics.Groups['status'].Value -eq 'pass' -and
    $runtimeSemantics.Groups['lifecycle'].Value -eq 'true' -and
    $runtimeSemantics.Groups['additiveEdit'].Value -eq 'true' -and
    $runtimeSemantics.Groups['relations'].Value -eq 'true' -and
    $runtimeSemantics.Groups['physicsForce'].Value -eq 'true' -and
    $runtimeSemantics.Groups['hookError'].Value -eq 'true' -and
    $runtimeSemantics.Groups['message'].Value -eq 'true' -and
    $runtimeSemantics.Groups['visual'].Value -eq 'true' -and
    $runtimeSemantics.Groups['detail'].Value -eq 'complete'
$checks['BehaviorRuntimeVisual'] = $run.Captures.'BehaviorRuntime'.Captured -and
    (Test-ImageDimensions -Path $run.Captures.'BehaviorRuntime'.Path `
        -Width $PlayerWidth -Height $PlayerHeight) -and
    $log.Contains(
        'Behavior runtime visual: stage=active call=true start=true pulse=true')
$checks['BehaviorCInterface'] = $log.Contains('Behavior C interface: checks=511 code=0')
foreach ($name in @('BehaviorTransportTest', 'BehaviorPatchTest', 'BehaviorFacadeTest')) {
    $checks[$name] = $flow.Verdicts.Contains($name) -and
        $flow.Verdicts[$name].Started -and $flow.Verdicts[$name].State -eq 'pass' -and
        $flow.Verdicts[$name].Detail -eq 'complete'
}
$checks['BehaviorPatchVisual'] =
    $run.Captures.'BehaviorPatch-baseline'.Captured -and
    $run.Captures.'BehaviorPatch-active'.Captured -and
    $run.Captures.'BehaviorPatch-restored'.Captured -and
    (Test-ImageDimensions -Path $run.Captures.'BehaviorPatch-baseline'.Path `
        -Width $PlayerWidth -Height $PlayerHeight) -and
    (Test-ImageDimensions -Path $run.Captures.'BehaviorPatch-active'.Path `
        -Width $PlayerWidth -Height $PlayerHeight) -and
    (Test-ImageDimensions -Path $run.Captures.'BehaviorPatch-restored'.Path `
        -Width $PlayerWidth -Height $PlayerHeight) -and
    $log.Contains('Behavior patch visual: stage=baseline ') -and
    $log.Contains('Behavior patch visual: stage=active ') -and
    $log.Contains('Behavior patch visual: stage=restored ')
# Without the AngelScript runtime there is no script Mod to insert the block,
# so the probe declares the skip instead of reporting a hook it never saw.
$checks['ScriptHookRetirement'] = $(if ($DisableAngelScript) {
        $log.Contains(
            'ScriptHook retirement: skipped=true reason=angelscript-disabled')
    } elseif ($HookFault -ne 'None') {
        $scriptHook.Success -and $scriptHook.Groups['status'].Value -eq 'pass' -and
        $scriptHook.Groups['installed'].Value -eq 'true' -and
        $log.Contains('ScriptHookRetirement installed=true')
    } else {
        $scriptHook.Success -and
        $scriptHook.Groups['status'].Value -eq 'pass' -and
        $scriptHook.Groups['installed'].Value -eq 'true' -and
        $log.Contains('ScriptHookRetirement installed=true') -and
        ([regex]::Matches($log,
            'ScriptHookRetirement callback=1 uninstall=true').Count -eq 1) -and
        $log.Contains('ScriptHookRetirement retired=true callbacks=1')
    })
if (-not $DisableAngelScript) {
    $api = if (Test-Path -LiteralPath $apiPath) { [IO.File]::ReadAllText($apiPath) }
    $reference = [IO.File]::ReadAllText((Join-Path $layout.RepoRoot 'docs/api/bml-script-mod-api.as'))
    $checks['ScriptApi'] = $api -ceq $reference.Replace("`r`n", "`n")
    if ($api) {
        Move-Item -LiteralPath $apiPath -Destination (Join-Path $ArtifactsDirectory 'bml-script-mod-api.as') -Force
    }
    $checks['ContextCopies'] = $log.Contains('Behavior context copies: status=pass')
    $checks['FacadeBindings'] = $log.Contains('Facade bindings: status=pass')
    $checks['BehaviorScriptApi'] = $log.Contains('Behavior script calls: status=pass')
    $checks['BehaviorScriptCallbacks'] = $log -match 'Behavior script callbacks: status=pass hook=[1-9][0-9]*'
    $checks['BehaviorScriptOwnerRetirement'] =
        -not $log.Contains('Script mod bml.lifecycle.player.test runtime release failed') -and
        -not $log.Contains('Failed to unregister BML AngelScript bindings') -and
        -not $log.Contains('CKAS_INUSE')
}
# BehaviorRuntimeSemantics deliberately throws from one hook twice. Only
# its first invocation may reach the callback and produce a diagnostic.
$errors = [regex]::Matches($log, '(?m)\[[^\]\r\n]*/ERROR\]:[^\r\n]*')
if ($HookFault -ne 'None') {
    $expected = '^\[ModLoader/ERROR\]: Script mod bml\.lifecycle\.player\.test failed: phase=callback code=\d+ message=HookBlock callback failed: expected HookBlock fault ' + $HookFault + '$'
    $checks['ScriptHookFault'] = @($errors | Where-Object { $_.Value -match $expected }).Count -eq 1
    $errors = @($errors | Where-Object { $_.Value -notmatch $expected })
}
$checks['HookFaultIsolated'] = $errors.Count -eq 1 -and
    $errors[0].Value -match '^\[ModLoader/ERROR\]: Behavior patch [0-9]+: hook callback disabled$'
$checks['CleanExecuteBB'] = -not $log.Contains('ExecuteBB::')

$failedChecks = @($checks.GetEnumerator() | Where-Object { -not $_.Value } |
    ForEach-Object Key)

$result = [pscustomobject]@{
    Status = $(if ($failedChecks.Count -eq 0) { 'pass' } else { 'fail' })
    BallanceRoot = $run.BallanceRoot
    Visible = $run.WindowActivated
    AngelScriptDisabled = [bool]$DisableAngelScript
    SetupDialogAccepted = $run.SetupDialogAccepted
    PlayerExitCode = $run.PlayerExitCode
    PlayerTimedOut = $run.TimedOut
    SourceHash = Get-BMLOptionalHash $BuildDll
    DriverModHash = Get-BMLOptionalHash $DriverMod
    RuntimeSemanticsModHash = Get-BMLOptionalHash $RuntimeSemanticsMod
    TransportModHash = Get-BMLOptionalHash $TransportMod
    DeletionModHash = Get-BMLOptionalHash $DeletionMod
    PatchModHash = Get-BMLOptionalHash $PatchMod
    FacadeModHash = Get-BMLOptionalHash $FacadeMod
    ScriptHookModHash = Get-BMLOptionalHash $ScriptHookMod
    FixtureHash = Get-BMLOptionalHash $FixtureDll
    TransportFixtureHash = Get-BMLOptionalHash $TransportFixture
    ScriptModHash = Get-BMLOptionalHash $ScriptMod
    AngelScriptDllHash = Get-BMLOptionalHash $AngelScriptDll
    BmlConfigHash = Get-BMLOptionalHash $BmlConfig
    ArtifactsDirectory = $run.ArtifactsDirectory
    Screenshot = $run.Screenshot
    TutorialScreenshot = $run.TutorialScreenshot
    Captures = $run.Captures
    Trace = $run.Trace
    PlayerTrace = $run.PlayerTrace
    Flow = $flow.Flow
    Probes = $flow.Verdicts
    Checks = [pscustomobject]$checks
    FailedChecks = $failedChecks
}

$result
if ($failedChecks.Count -gt 0) {
    throw "Behavior acceptance test failed: $($failedChecks -join ', ')"
}
