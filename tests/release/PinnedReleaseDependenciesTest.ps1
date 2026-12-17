[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$SourceRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-ContainsLiteral {
    param([string]$Text, [string]$Expected, [string]$Message)
    if (-not $Text.Contains($Expected, [System.StringComparison]::Ordinal)) {
        throw $Message
    }
}

$buildYaml = Get-Content -LiteralPath (Join-Path $SourceRoot '.github\workflows\build.yml') -Raw
$unpinnedActions = @(
    Select-String `
        -Path (Join-Path $SourceRoot '.github\workflows\*.yml') `
        -Pattern '^\s*uses:\s+[^\s#]+@v\d' `
)
if ($unpinnedActions.Count -ne 0) {
    throw "GitHub Actions must use commit SHAs: $($unpinnedActions.Line -join ', ')"
}
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected 'VIRTOOLS_SDK_REF: 175bcb12d829c687359b90615be53524cdba0132' `
    -Message 'The Virtools SDK checkout must use the reviewed commit SHA.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected 'CKANGELSCRIPT_REF: 303826b1de2c7d94763911355d4e35d1a407378e' `
    -Message 'CKAngelScript must use the reviewed commit SHA.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected 'ANGELSCRIPT_SDK_SHA256: f029bea4e52c360c750d3a805b80f9317d177241fadbc8f93845e38355d11287' `
    -Message 'The AngelScript SDK must use the reviewed SHA-256 digest.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected '-DCKAS_ANGELSCRIPT_SHA256=${{ env.ANGELSCRIPT_SDK_SHA256 }}' `
    -Message 'CKAngelScript must validate the downloaded SDK.'

Write-Host 'GitHub Actions, Virtools SDK, CKAngelScript and AngelScript versions are fixed.'
