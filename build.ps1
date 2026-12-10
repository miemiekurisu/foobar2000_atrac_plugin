param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [string]$SdkDir = ''
)

$ErrorActionPreference = 'Stop'

$msbuild = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path -LiteralPath $vswhere) {
    $msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild `
        -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
}
if (-not $msbuild) {
    $fallback = 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe'
    if (Test-Path -LiteralPath $fallback) {
        $msbuild = $fallback
    }
}
if (-not $msbuild) {
    throw 'MSBuild not found. Install Visual Studio 2026 with the C++ workload.'
}

$sdkArgs = @()
if ($SdkDir) {
    $resolvedSdk = (Resolve-Path -LiteralPath $SdkDir).Path
    $sdkArgs += "/p:FooSdkDir=$resolvedSdk"
}

& $msbuild (Join-Path $PSScriptRoot 'foo_input_atrac.vcxproj') `
    "/p:Configuration=$Configuration" /p:Platform=x64 /p:PlatformToolset=v145 /m /v:minimal @sdkArgs
if ($LASTEXITCODE -ne 0) {
    throw "Plugin build failed with exit code $LASTEXITCODE"
}
Write-Host "Built: $(Join-Path $PSScriptRoot "build\$Configuration\foo_input_atrac.dll")"
