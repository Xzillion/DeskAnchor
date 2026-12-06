param(
    [Parameter(Mandatory)][string]$Executable,
    [string]$WixBin = (Join-Path $env:WIX 'bin'),
    [string]$OutputDirectory = 'dist'
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'release-version.ps1')
$version = Get-DeskAnchorVersion
$binary = Get-Item -LiteralPath $Executable
if ($binary.VersionInfo.ProductVersion -cne $version.ToString()) {
    throw "DeskAnchor.exe must have ProductVersion $version. Rebuild it before packaging."
}
$repo = Split-Path $PSScriptRoot
$out = (New-Item -ItemType Directory -Force $OutputDirectory).FullName
$work = (New-Item -ItemType Directory -Force (Join-Path $repo 'build\installer')).FullName
$object = Join-Path $work 'DeskAnchor.wixobj'
$msi = Join-Path $out "DeskAnchor-$version-windows-x64.msi"
$versionKey = '{0:X2}{1:X2}{2:X4}' -f $version.Major, $version.Minor, $version.Build
& (Join-Path $WixBin 'candle.exe') -nologo -arch x64 "-dVersion=$version" "-dVersionKey=$versionKey" "-dExecutable=$($binary.FullName)" "-dIconPath=$repo\src\app.ico" -out $object (Join-Path $repo 'installer\DeskAnchor.wxs')
if ($LASTEXITCODE) { throw 'WiX compilation failed.' }
& (Join-Path $WixBin 'light.exe') -nologo -spdb -ext WixUIExtension -ext WixUtilExtension -cultures:zh-CN -out $msi $object
if ($LASTEXITCODE) { throw 'MSI linking or validation failed.' }
$digest = (Get-FileHash -LiteralPath $msi -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$msi.sha256", "$digest  $([IO.Path]::GetFileName($msi))`n", [Text.Encoding]::ASCII)
Write-Host "Packaged $msi"
