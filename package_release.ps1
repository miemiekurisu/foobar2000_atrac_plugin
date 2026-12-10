param(
    [string]$Version = '',
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [string]$SdkDir = '',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

$projectRoot = $PSScriptRoot
$mainSource = Join-Path $projectRoot 'src\main.cpp'
if (-not (Test-Path -LiteralPath $mainSource)) {
    throw "Component source not found: $mainSource"
}
$mainText = Get-Content -LiteralPath $mainSource -Raw
if ($mainText -notmatch 'DECLARE_COMPONENT_VERSION\(\s*"[^"]+",\s*"([0-9]+\.[0-9]+\.[0-9]+)"') {
    throw 'Unable to read the component version from src\main.cpp.'
}
$sourceVersion = $Matches[1]
if (-not $Version) {
    $Version = $sourceVersion
}
if ($Version -ne $sourceVersion) {
    throw "Requested version $Version does not match component version $sourceVersion."
}

if (-not $SkipBuild) {
    $buildArgs = @('-Configuration', $Configuration)
    if ($SdkDir) {
        $buildArgs += @('-SdkDir', $SdkDir)
    }
    & (Join-Path $projectRoot 'build.ps1') @buildArgs
}

$dll = Join-Path $projectRoot "build\$Configuration\foo_input_atrac.dll"
if (-not (Test-Path -LiteralPath $dll)) {
    throw "Built component not found: $dll"
}

$releaseDir = Join-Path $projectRoot 'release'
New-Item -ItemType Directory -Path $releaseDir -Force | Out-Null
$archiveName = "foo_input_atrac-$Version.fb2k-component"
$archive = Join-Path $releaseDir $archiveName
$hashFile = "$archive.sha256"
Remove-Item -LiteralPath $archive -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $hashFile -ErrorAction SilentlyContinue

$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("foo_input_atrac_package_" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath $dll -Destination (Join-Path $stage 'foo_input_atrac.dll')
    Compress-Archive -LiteralPath (Join-Path $stage 'foo_input_atrac.dll') `
        -DestinationPath $archive -CompressionLevel Optimal
} finally {
    $tempRoot = [System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\') + '\'
    $stageFull = [System.IO.Path]::GetFullPath($stage)
    if (-not $stageFull.StartsWith($tempRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to remove unexpected staging path: $stageFull"
    }
    if (Test-Path -LiteralPath $stageFull) {
        [System.IO.Directory]::Delete($stageFull, $true)
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($archive)
try {
    $entries = @($zip.Entries | ForEach-Object { $_.FullName })
} finally {
    $zip.Dispose()
}
if ($entries.Count -ne 1 -or $entries[0] -ne 'foo_input_atrac.dll') {
    throw "Unexpected component archive contents: $($entries -join ', ')"
}

$hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -LiteralPath $hashFile -Value "$hash  $archiveName" -Encoding Ascii

Write-Host "Created: $archive"
Write-Host "SHA256:  $hash"
