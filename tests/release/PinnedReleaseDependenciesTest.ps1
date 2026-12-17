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
    -Expected 'CKANGELSCRIPT_VERSION: v0.6.0' `
    -Message 'CKAngelScript must use the reviewed release.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected 'CKANGELSCRIPT_RELEASE_SHA256: 45d12655b9755b2415026e03d5db43e0c8f8c756f4196ef9a0ea064c12429217' `
    -Message 'CKAngelScript must use the reviewed release SHA-256 digest.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected '(Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $env:CKANGELSCRIPT_RELEASE_SHA256' `
    -Message 'Check the CKAngelScript ZIP before extracting it.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected 'ANGELSCRIPT_SDK_SHA256: f029bea4e52c360c750d3a805b80f9317d177241fadbc8f93845e38355d11287' `
    -Message 'The AngelScript SDK must use the reviewed SHA-256 digest.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected '(Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $env:ANGELSCRIPT_SDK_SHA256' `
    -Message 'Verify the standalone AngelScript SDK used by preflight tests.'
Assert-ContainsLiteral `
    -Text $buildYaml `
    -Expected '-DBML_TEST_ANGELSCRIPT_LIBRARY=$env:GITHUB_WORKSPACE\build\engine-test\angelscript.lib' `
    -Message 'Release CI must still run the preflight tests with the real engine.'

Write-Host 'GitHub Actions, Virtools SDK, CKAngelScript and AngelScript versions are fixed.'
