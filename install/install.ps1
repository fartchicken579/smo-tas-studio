# Installs TAS Studio into Eden (Windows PowerShell 5 or newer). Started by Install.bat and Uninstall.bat.
# -Eden <path of eden.exe or its folder>  -Version normal|light  -Yes = no questions  -Remove = take it out again
param([string]$Eden = '', [ValidateSet('', 'normal', 'light')][string]$Version = '', [switch]$Yes, [switch]$Remove, [string]$Home_ = '')      # -Home_ = the folder that is kept (updater)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$title = '0100000000010000'      # Super Mario Odyssey
$latin = [Text.Encoding]::GetEncoding(28591)      # keeps every byte of the settings file as it is

function Stop-Here([string]$text) { Write-Host ''; Write-Host $text -ForegroundColor Red; exit 1 }
function Read-Ini([string]$file) { if (Test-Path -LiteralPath $file) { $latin.GetString([IO.File]::ReadAllBytes($file)) } else { '' } }
function Get-Value([string]$text, [string]$section, [string]$key) {
    $m = [regex]::Match($text, '(?ms)^\[' + [regex]::Escape($section) + '\]\r?$(.*?)(?=^\[|\z)')
    if (-not $m.Success) { return $null }
    $v = [regex]::Match($m.Groups[1].Value, '(?m)^' + [regex]::Escape($key) + '=([^\r\n]*)')
    if ($v.Success) { return $v.Groups[1].Value }
    return $null
}
function Set-Value([string]$text, [string]$section, [string]$key, $value) {      # $null = take the line out
    $head = [regex]::Match($text, '(?m)^\[' + [regex]::Escape($section) + '\][^\r\n]*(\r?\n|\z)')
    if (-not $head.Success) {
        if ($null -eq $value) { return $text }
        if ($text -and -not $text.EndsWith("`n")) { $text += "`r`n" }
        return $text + "[$section]`r`n$key=$value`r`n"
    }
    $start = $head.Index + $head.Length
    $next = [regex]::new('(?m)^\[').Match($text, $start)
    $end = if ($next.Success) { $next.Index } else { $text.Length }
    $body = $text.Substring($start, $end - $start)
    $line = [regex]::new('(?m)^' + [regex]::Escape($key) + '=[^\r\n]*(\r?\n|\z)').Match($body)
    $new = if ($null -eq $value) { '' } else { "$key=$value`r`n" }
    if ($line.Success) { $body = $body.Substring(0, $line.Index) + $new + $body.Substring($line.Index + $line.Length) } else { $body = $new + $body }
    $before = $text.Substring(0, $start)
    if ($new -and -not $before.EndsWith("`n")) { $before += "`r`n" }
    return $before + $body + $text.Substring($end)
}
function Write-Ini([string]$file, [string]$text) { New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null; [IO.File]::WriteAllBytes($file, $latin.GetBytes($text)) }

Write-Host 'TAS Studio for Super Mario Odyssey 1.0.0' -ForegroundColor Yellow
Write-Host ''

# ---- where is Eden
if (-not $Eden) {
    Write-Host 'Choose your eden.exe in the window that opens now.'
    Add-Type -AssemblyName System.Windows.Forms
    $pick = New-Object System.Windows.Forms.OpenFileDialog
    $pick.Title = 'Where is your eden.exe?'
    $pick.Filter = 'Eden (eden.exe)|eden.exe|Programs (*.exe)|*.exe'
    if ($pick.ShowDialog() -ne 'OK') { Stop-Here 'Nothing was chosen, so nothing was changed.' }
    $Eden = $pick.FileName
}
$Eden = $Eden.Trim('"')
if (-not (Test-Path -LiteralPath $Eden)) { Stop-Here "Not found: $Eden" }
$folder = if (Test-Path -LiteralPath $Eden -PathType Container) { (Resolve-Path -LiteralPath $Eden).ProviderPath } else { Split-Path (Resolve-Path -LiteralPath $Eden).ProviderPath }
if (-not (Test-Path -LiteralPath (Join-Path $folder 'eden.exe'))) { Stop-Here "There is no eden.exe in $folder" }
$user = Join-Path $folder 'user'      # portable Eden keeps everything beside the program
if (-not (Test-Path -LiteralPath $user)) { $user = Join-Path $env:APPDATA 'eden' }
$ini = Join-Path $user 'config\qt-config.ini'
if (-not (Test-Path -LiteralPath $ini)) { Stop-Here "Eden has no settings yet ($ini).`nStart Eden once, set it up until Super Mario Odyssey runs, close it, then try again." }
$running = Get-Process eden -ErrorAction SilentlyContinue | Where-Object { $_.Path -and (Split-Path $_.Path) -eq $folder }
if ($running) { Stop-Here "Eden is still running. Close it and start this again.`n(If no window is open, end 'eden.exe' in the Task Manager: it sometimes stays behind.)" }

$text = Read-Ini $ini
function Get-Folder([string]$key, [string]$usual) {
    $v = Get-Value $text 'Data%20Storage' $key
    if (-not $v) { $v = Get-Value $text 'Data Storage' $key }
    if ($v) { $v = $v.Trim('"') -replace '\\\\', '\' -replace '/', '\' }
    if ($v -and (Test-Path -LiteralPath $v)) { return $v }
    return (Join-Path $user $usual)
}
$load = Join-Path (Get-Folder 'load_directory' 'load') $title
$sd = Get-Folder 'sdmc_directory' 'sdmc'
$mod = Join-Path $load 'TAS Studio'
$note = Join-Path $mod 'installed.json'
$aside = Join-Path $user 'TAS Studio - other mods'
$game = Join-Path $user "config\custom\$title.ini"
Write-Host "Eden:     $folder"
Write-Host "Mod:      $mod"
Write-Host "SD card:  $sd"
Write-Host ''

# what is changed in Eden: file, section, key, value
$wanted = @(
    @($ini, 'Controls', 'keyboard_enabled', 'true'), @($ini, 'Controls', 'mouse_enabled', 'true'),
    @($ini, 'Controls', 'player_1_connected', 'true'),      # the second controller, for two player TASes (Eden counts from 0)
    @($ini, 'UI', 'Shortcuts\Main%20Window\Toggle%20Turbo%20Speed\KeySeq', ''),
    @($ini, 'UI', 'Shortcuts\Main%20Window\Direct%20Connect%20to%20Room\KeySeq', ''),
    @($ini, 'UI', 'Shortcuts\Main%20Window\Toggle%20Performance%20Overlay\KeySeq', ''))
$old = $null
if (Test-Path -LiteralPath $note) { $old = Get-Content -Raw -LiteralPath $note | ConvertFrom-Json }

function Restore-Settings {
    foreach ($c in $old.changes) {
        $t = Read-Ini $c.file
        if ((Get-Value $t $c.section $c.key) -eq $c.set) { Write-Ini $c.file (Set-Value $t $c.section $c.key $c.was) }      # changed by you since: left alone
    }
}

if ($Remove) {
    if (-not $old) { Stop-Here 'TAS Studio is not installed in this Eden.' }
    Restore-Settings
    foreach ($n in $old.aside) { $from = Join-Path $aside $n; if ((Test-Path -LiteralPath $from) -and -not (Test-Path -LiteralPath (Join-Path $load $n))) { Move-Item -LiteralPath $from -Destination $load } }
    foreach ($f in 'exefs\subsdk4', 'exefs\main.npdm', 'installed.json') { $p = Join-Path $mod $f; if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p } }
    foreach ($f in (Join-Path $mod 'exefs'), $mod) { if ((Test-Path -LiteralPath $f) -and -not (Get-ChildItem -Force -LiteralPath $f)) { Remove-Item -LiteralPath $f } }
    Write-Host 'TAS Studio is out. Your settings and other mods are back as they were.' -ForegroundColor Green
    Write-Host "Your TASes are still in $sd\smo\tas\studio"
    exit 0
}

# ---- how much memory
if (-not $Version) {
    $ram = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB)
    $best = if ($ram -ge 24) { 'normal' } else { 'light' }
    Write-Host "This PC has $ram GB of RAM."
    if ($ram -lt 15) { Write-Host 'That is less than the 16 GB TAS Studio needs. It will probably be very slow or crash.' -ForegroundColor Yellow }
    Write-Host '  1  Normal  goes back about 350 frames, needs about 11 GB'
    Write-Host '  2  Light   goes back about 20 frames,  needs about 9 GB (savestates work the same)'
    $Version = $best
    if (-not $Yes) {
        $a = Read-Host "Type 1 or 2, or just press Enter for $best"
        if ($a -eq '1') { $Version = 'normal' } elseif ($a -eq '2') { $Version = 'light' }
    }
}

# ---- LunaKit and others that use the same slot can not run at the same time
$moved = @(); if ($old) { $moved = @($old.aside) }
$others = @(); if (Test-Path -LiteralPath $load) { $others = @(Get-ChildItem -LiteralPath $load -Directory | Where-Object { $_.Name -ne 'TAS Studio' -and (Test-Path -LiteralPath (Join-Path $_.FullName 'exefs\subsdk4')) }) }
if ($others) {
    Write-Host ''
    Write-Host "These mods can not run together with TAS Studio: $($others.Name -join ', ')" -ForegroundColor Yellow
    Write-Host 'They are moved aside, not deleted. Uninstall.bat puts them back.'
    if (-not $Yes) { if ((Read-Host 'Press Enter to go on, or type N to stop') -match '^[nN]') { Stop-Here 'Nothing was changed.' } }
    New-Item -ItemType Directory -Force $aside | Out-Null
    foreach ($o in $others) {
        $to = Join-Path $aside $o.Name
        if (Test-Path -LiteralPath $to) { Stop-Here "There is already a mod named $($o.Name) in $aside. Move one of them away first." }
        Move-Item -LiteralPath $o.FullName -Destination $aside; $moved += $o.Name
    }
}

# ---- files
New-Item -ItemType Directory -Force (Join-Path $mod 'exefs') | Out-Null
Copy-Item -Force (Join-Path $here 'mod\exefs\*') (Join-Path $mod 'exefs')
Copy-Item -Force -Recurse (Join-Path $here 'sdmc\*') $sd
$live = Join-Path $(if ($Home_) { $Home_ } else { Split-Path $here }) 'live'      # so that Live script.bat knows where the scripts go
if (Test-Path -LiteralPath $live) { [IO.File]::WriteAllText((Join-Path $live 'where.txt'), $sd) }

# ---- settings: a copy of the file first, and the old values in installed.json
if ($old) { Restore-Settings } else { Copy-Item -Force -LiteralPath $ini "$ini.before-tas-studio" }
$layout = if ($Version -eq 'light') { '1' } else { '2' }      # 6 or 8 GB for the game, only for Super Mario Odyssey
$wanted += , @($game, 'Core', 'memory_layout_mode', $layout)
$wanted += , @($game, 'Core', 'memory_layout_mode\default', 'false')
$wanted += , @($game, 'Core', 'memory_layout_mode\use_global', 'false')
$changes = @()
foreach ($w in $wanted) {
    $keys = @(, @($w[2], $w[3])); if ($w[0] -eq $ini) { $keys += , @("$($w[2])\default", 'false') }
    foreach ($k in $keys) {
        $t = Read-Ini $w[0]
        $changes += [ordered]@{ file = $w[0]; section = $w[1]; key = $k[0]; was = (Get-Value $t $w[1] $k[0]); set = $k[1] }
        Write-Ini $w[0] (Set-Value $t $w[1] $k[0] $k[1])
    }
}
[ordered]@{ version = $Version; aside = $moved; changes = $changes } | ConvertTo-Json -Depth 5 | Set-Content -Encoding UTF8 -LiteralPath $note

$keep = if ($Home_) { $Home_ } else { Split-Path $here }      # Update.bat uses the same Eden and version again
$stateFile = Join-Path $keep 'install\installed.txt'
$build = @(); if (Test-Path -LiteralPath $stateFile) { $build = @([IO.File]::ReadAllLines($stateFile) | Where-Object { $_ -match '^build=' }) }
[IO.File]::WriteAllLines($stateFile, [string[]](@("eden=$folder", "version=$Version") + $build))
Write-Host ''
Write-Host "Done, TAS Studio ($Version) is installed." -ForegroundColor Green
Write-Host 'Start Super Mario Odyssey in Eden, load your save, then press Tab.'
