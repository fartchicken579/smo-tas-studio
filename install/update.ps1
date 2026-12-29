# Gets the newest TAS Studio from GitHub and installs it over the old one. Started by Update.bat. Windows PowerShell 5 or newer.
# -Source <zip file> = take this one instead of GitHub (tests)
param([string]$Source = '', [switch]$Yes)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'      # the progress bar makes downloads many times slower
$repo = 'fartchicken579/smo-tas-studio'
$here = Split-Path $PSScriptRoot
function Stop-Here([string]$text) { Write-Host ''; Write-Host $text -ForegroundColor Red; exit 1 }

Write-Host 'TAS Studio updater' -ForegroundColor Yellow
Write-Host ''
$state = Join-Path $PSScriptRoot 'installed.txt'      # which Eden and which version, written by the installer
$eden = ''; $version = ''; $have = ''
if (Test-Path -LiteralPath $state) {
    foreach ($l in [IO.File]::ReadAllLines($state)) {
        if ($l -match '^eden=(.*)$') { $eden = $Matches[1] }
        if ($l -match '^version=(.*)$') { $version = $Matches[1] }
        if ($l -match '^build=(.*)$') { $have = $Matches[1] }
    }
}

[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$new = ''
if (-not $Source) {
    try {
        $c = Invoke-RestMethod -UseBasicParsing -Headers @{ 'User-Agent' = 'tas-studio-update' } "https://api.github.com/repos/$repo/commits/main"
        $new = $c.sha
        Write-Host "Newest version: $(([datetime]$c.commit.committer.date).ToLocalTime().ToString('d MMMM yyyy, HH:mm'))"
        Write-Host "  $(($c.commit.message -split "`n")[0])"
    } catch { Stop-Here "GitHub can not be reached: $($_.Exception.Message)" }
    if ($new -eq $have) { Write-Host ''; Write-Host 'You have the newest version already.' -ForegroundColor Green; exit 0 }
}

$work = Join-Path ([IO.Path]::GetTempPath()) ('tas-studio-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $work | Out-Null
try {
    $zip = Join-Path $work 'new.zip'
    if ($Source) { Copy-Item -LiteralPath $Source $zip } else {
        Write-Host 'Downloading ...'
        try { Invoke-WebRequest -UseBasicParsing -Headers @{ 'User-Agent' = 'tas-studio-update' } "https://github.com/$repo/archive/$new.zip" -OutFile $zip } catch { Stop-Here "The download did not work: $($_.Exception.Message)" }
    }
    try { Expand-Archive -LiteralPath $zip -DestinationPath $work } catch { Stop-Here 'The download is broken. Nothing was changed, try again.' }
    $root = Get-ChildItem -LiteralPath $work -Directory | Select-Object -First 1
    if (-not $root -or -not (Test-Path -LiteralPath (Join-Path $root.FullName 'install\install.ps1')) -or -not (Test-Path -LiteralPath (Join-Path $root.FullName 'install\mod\exefs\subsdk4'))) { Stop-Here 'The download is not complete. Nothing was changed, try again.' }

    # the installer of the new version does the rest; it stops by itself while Eden is running
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + (Join-Path $root.FullName 'install\install.ps1') + '"'))
    if ($eden) { $a += @('-Eden', ('"' + $eden + '"'), '-Yes') } else { Write-Host 'This is the first update, so please choose your Eden once.' }
    if ($version) { $a += @('-Version', $version) }
    New-Item -ItemType Directory -Force (Join-Path $here 'live') | Out-Null      # an old version has none
    $a += @('-Home_', ('"' + $here + '"'))
    $p = Start-Process powershell -ArgumentList $a -NoNewWindow -Wait -PassThru
    if ($p.ExitCode) { Stop-Here 'Not updated. The version you had is still there.' }

    # this folder too: everything but what belongs to this PC
    foreach ($f in Get-ChildItem -Force -LiteralPath $root.FullName) { Copy-Item -Force -Recurse -LiteralPath $f.FullName -Destination $here }
    if ($new) {
        $lines = @(); if (Test-Path -LiteralPath $state) { $lines = @([IO.File]::ReadAllLines($state) | Where-Object { $_ -notmatch '^build=' }) }
        [IO.File]::WriteAllLines($state, [string[]]($lines + "build=$new"))
    }
    Write-Host ''
    Write-Host 'Updated. Your TASes and settings are untouched.' -ForegroundColor Green
} finally {
    if ($work -and (Split-Path $work -Leaf) -like 'tas-studio-*' -and (Test-Path -LiteralPath $work)) { Remove-Item -Recurse -Force -LiteralPath $work }
}
