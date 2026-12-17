[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    & .\build.cmd
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
    $version = (Get-Item -LiteralPath .\build\HoverZoom.exe).VersionInfo.ProductVersion
    $zip = Join-Path $PSScriptRoot 'build\wix314-binaries.zip'
    $tools = Join-Path $PSScriptRoot 'build\wix'
    $hash = '6AC824E1642D6F7277D0ED7EA09411A508F6116BA6FAE0AA5F2C7DAA2FF43D31'
    if (-not (Test-Path -LiteralPath $zip)) {
        Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/wixtoolset/wix3/releases/download/wix3141rtm/wix314-binaries.zip' -OutFile $zip
    }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $hash) { throw 'Unexpected WiX archive checksum' }
    Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
    & "$tools\candle.exe" -nologo -arch x64 "-dVersion=$version" -out build\HoverZoom.wixobj HoverZoom.wxs
    if ($LASTEXITCODE -ne 0) { throw 'WiX compiler failed' }
    $msi = "build\HoverZoom-$version-x64.msi"
    # Same-version rebuilds are replaceable (ICE61). Installs are per-user only (ICE91).
    & "$tools\light.exe" -nologo -sice:ICE61 -sice:ICE91 -out $msi build\HoverZoom.wixobj
    if ($LASTEXITCODE -ne 0) { throw 'WiX linker failed' }
    Get-FileHash -LiteralPath $msi
} finally {
    Pop-Location
}
