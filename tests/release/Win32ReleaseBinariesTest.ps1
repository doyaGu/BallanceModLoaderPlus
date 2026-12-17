[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$SourceRoot,
    [Parameter(Mandatory = $true)][string]$RuntimeDll
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $SourceRoot 'scripts\lib\BMLReleaseFiles.psm1') -Force

function Assert-ImageRejected {
    param([string]$Name, [scriptblock]$Action)
    try {
        & $Action
    } catch {
        if ($_.Exception.Message.Contains('Invalid Win32 image') -and
            $_.Exception.Message.Contains($Name)) {
            return
        }
        throw
    }
    throw "Expected invalid image to be rejected: $Name"
}

function New-ImageZip {
    param([string]$Path, [string]$Name, [byte[]]$Bytes)
    $archive = [IO.Compression.ZipFile]::Open($Path, [IO.Compression.ZipArchiveMode]::Create)
    try {
        $stream = $archive.CreateEntry($Name).Open()
        try {
            $stream.Write($Bytes, 0, $Bytes.Length)
        } finally {
            $stream.Dispose()
        }
    } finally {
        $archive.Dispose()
    }
}

$root = [IO.Directory]::CreateTempSubdirectory('bml-pe-').FullName
try {
    $dll = [IO.File]::ReadAllBytes($RuntimeDll)
    $pe = [BitConverter]::ToInt32($dll, 0x3c)
    $exe = $dll.Clone()
    $exe[$pe + 23] = $exe[$pe + 23] -band 0xdf
    $wrongMachine = $dll.Clone()
    [BitConverter]::GetBytes([uint16]0x8664).CopyTo($wrongMachine, $pe + 4)
    $wrongMagic = $dll.Clone()
    [BitConverter]::GetBytes([uint16]0x20b).CopyTo($wrongMagic, $pe + 24)
    $wrongSignature = $dll.Clone()
    $wrongSignature[$pe] = 0
    $badOffset = $dll.Clone()
    [BitConverter]::GetBytes([int]::MaxValue).CopyTo($badOffset, 0x3c)
    $truncated = $dll.Clone()
    [Array]::Resize([ref]$truncated, $pe + 512)

    $mods = [IO.Directory]::CreateDirectory((Join-Path $root 'Mods')).FullName
    $updater = Join-Path $root 'Updater.exe'
    [IO.File]::WriteAllBytes($updater, $exe)
    [IO.File]::WriteAllBytes((Join-Path $mods 'Valid.bmodp'), $dll)
    [IO.File]::WriteAllText((Join-Path $mods 'LICENSE'), 'not an image')
    New-ImageZip (Join-Path $mods 'Valid.zip') 'Valid.bmodp' $dll
    Assert-BMLReleaseBinaries -Path $root
    Assert-BMLReleaseBinaries -Path $RuntimeDll

    foreach ($case in @(
        @{ Name = 'WrongMachine.DLL'; Bytes = $wrongMachine },
        @{ Name = 'WrongMagic.dll'; Bytes = $wrongMagic },
        @{ Name = 'BadSignature.dll'; Bytes = $wrongSignature },
        @{ Name = 'Offset.dll'; Bytes = $badOffset },
        @{ Name = 'Short.dll'; Bytes = [byte[]](77, 90) },
        @{ Name = 'Truncated.dll'; Bytes = $truncated },
        @{ Name = 'NotDll.dll'; Bytes = $exe },
        @{ Name = 'NotMod.bmodp'; Bytes = $exe },
        @{ Name = 'Updater.exe'; Bytes = $dll }
    )) {
        $file = Join-Path $root $case.Name
        [IO.File]::WriteAllBytes($file, $case.Bytes)
        Assert-ImageRejected $case.Name { Assert-BMLReleaseBinaries -Path $file }
    }

    New-ImageZip (Join-Path $mods 'Bad.zip') 'nested/Bad.bmodp' $wrongMachine
    Assert-ImageRejected 'Bad.zip/nested/Bad.bmodp' { Assert-BMLReleaseBinaries -Path $mods }

    # A self-consistent manifest cannot make a wrong-architecture DLL valid.
    $packageName = 'BMLPlus-Update-v1.2.3.zip'
    $package = Join-Path $root $packageName
    $entry = 'BuildingBlocks/BMLPlus.dll'
    New-ImageZip $package $entry $wrongMachine
    $manifest = @{
        schemaVersion = 1
        version = 'v1.2.3'
        package = @{ fileName = $packageName; sha256 = Get-BMLFileSha256 $package }
        managedFiles = @(@{
            path = $entry
            size = $wrongMachine.Length
            sha256 = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($wrongMachine)).ToLowerInvariant()
        })
    }
    Write-BMLUtf8NoBomText -Path (Join-Path $root 'BMLPlus-Update-v1.2.3.manifest.json') -Text ($manifest | ConvertTo-Json -Depth 5)
    Assert-ImageRejected $entry { Assert-BMLUpdaterManifestMatchesPackage -Directory $root -Version 'v1.2.3' }
} finally {
    $temp = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if ([IO.Path]::GetDirectoryName($root) -eq $temp.TrimEnd('\', '/') -and
        [IO.Path]::GetFileName($root).StartsWith('bml-pe-')) {
        Remove-Item -LiteralPath $root -Recurse -Force
    }
}
