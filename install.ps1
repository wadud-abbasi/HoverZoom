[CmdletBinding()]
param([switch]$Uninstall, [switch]$NoStartup, [switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
if ($Uninstall) {
    $root = 'Software\Microsoft\Windows\CurrentVersion\Uninstall'
    $installed = @(Get-ItemProperty -Path "HKCU:\$root\*","HKLM:\$root\*" -ErrorAction SilentlyContinue | Where-Object {
        $_.DisplayName -eq 'HoverZoom' -and $_.Publisher -eq 'HoverZoom' -and
        $_.WindowsInstaller -eq 1 -and $_.PSChildName -match '^\{[A-Fa-f0-9-]{36}\}$'
    })
    if ($installed.Count -eq 0) { Write-Output 'HoverZoom is not installed.'; return }
    if ($installed.Count -ne 1) { throw 'Multiple products found. Use Windows Installed apps to choose the version.' }
    $arguments = "/x $($installed[0].PSChildName)"
} else {
    $msi = Get-ChildItem -Path "$PSScriptRoot\build\HoverZoom-*-x64.msi" -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $msi) {
        & "$PSScriptRoot\package.ps1"
        $msi = Get-ChildItem -Path "$PSScriptRoot\build\HoverZoom-*-x64.msi" -File |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
    }
    $arguments = '/i "' + $msi.FullName + '"'
    if ($NoStartup) { $arguments += ' NOSTARTUP=1' }
    if ($NoLaunch) { $arguments += ' NOLAUNCH=1' }
}
$log = Join-Path $env:TEMP 'HoverZoom-setup.log'
$arguments += ' /qn /norestart /L*v "' + $log + '"'
$setup = Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" -ArgumentList $arguments -WindowStyle Hidden -PassThru
$setup.WaitForExit()
if ($setup.ExitCode -ne 0) { throw "Windows Installer returned $($setup.ExitCode). See $log" }
if ($Uninstall) {
    Write-Output 'Removed HoverZoom. Settings and user files were preserved.'
} else {
    Write-Output "Installed to $env:LOCALAPPDATA\HoverZoom"
}
