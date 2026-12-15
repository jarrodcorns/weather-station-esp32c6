<#
  Sedgefield Wind - one-line USB installer for the ESP32-C6 (Windows PowerShell 5.1+ or PowerShell 7)

  Fresh install (erases the board, then writes the latest release):
    irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1 | iex

  With options (port, firmware-only update that keeps settings + history, dry run):
    & ([scriptblock]::Create((irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1))) -Port COM7 -Update
    & ([scriptblock]::Create((irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1))) -DryRun

  Options: -Port COMx   -Update   -DryRun   -Yes (no confirmation)   -Tag v1.3.0 (default: latest release)   -Baud 460800
  The same options can be set as environment variables before "irm | iex":
    $env:WS_PORT='COM7'; $env:WS_UPDATE='1'; $env:WS_DRYRUN='1'

  It downloads the release files from GitHub, checks them against SHA256SUMS.txt, fetches the standalone
  esptool from github.com/espressif/esptool (no Python needed), finds the USB serial port, flashes and
  verifies. Files are cached in %LOCALAPPDATA%\SedgefieldWind.
#>
param(
  [string]$Port = '',
  [switch]$Update,
  [switch]$DryRun,
  [switch]$Yes,
  [string]$Tag = 'latest',
  [int]$Baud = 0
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

# ---------------------------------------------------------------- board settings
$Repo      = 'jarrodcorns/weather-station-esp32c6'
$Board     = 'ESP32-C6'
$Chip      = 'esp32c6'
$DefBaud   = 460800
$EsptoolFallbackTag = 'v5.7.0'

function Get-Plan([bool]$upd, [bool]$gsm) {
  if ($upd) { return @{ FlashArgs = @(); Parts = @(@{ Offset = '0xe000'; File = 'boot_app0.bin' }, @{ Offset = '0x10000'; File = 'firmware-esp32c6.bin' }) } }
  return @{ FlashArgs = @(); Parts = @(@{ Offset = '0x0'; File = 'full-flash-fresh-install-esp32c6-4MB.bin' }) }
}

# ---------------------------------------------------------------- helpers
function Say([string]$m, [string]$c = 'Gray') { Write-Host $m -ForegroundColor $c }
function Step([string]$m) { Write-Host ''; Write-Host "== $m" -ForegroundColor Cyan }

function Get-Url([string]$u, [string]$out) {
  for ($i = 1; $i -le 3; $i++) {
    try {
      Invoke-WebRequest -Uri $u -OutFile $out -UseBasicParsing -Headers @{ 'User-Agent' = 'SedgefieldWind-installer' }
      return
    } catch {
      if ($i -eq 3) { throw "download failed: $u ($($_.Exception.Message))" }
      Start-Sleep -Seconds 2
    }
  }
}

function Get-SerialPorts {
  $list = @()
  if ($IsLinux -or $IsMacOS) {
    foreach ($pat in '/dev/ttyUSB*', '/dev/ttyACM*', '/dev/cu.usbserial*', '/dev/cu.usbmodem*', '/dev/cu.wchusbserial*', '/dev/cu.SLAB*') {
      foreach ($f in (Get-Item $pat -ErrorAction SilentlyContinue)) { $list += [pscustomobject]@{ Port = $f.FullName; Name = $f.FullName; Usb = $true } }
    }
    return $list
  }
  try {
    $ents = Get-CimInstance -ClassName Win32_PnPEntity -ErrorAction Stop | Where-Object { $_.Name -match '\(COM\d+\)' }
    foreach ($e in $ents) {
      if ($e.Name -match '\((COM\d+)\)') {
        $isUsb = ($e.PNPDeviceID -like 'USB*') -or ($e.PNPDeviceID -like 'FTDIBUS*') -or ($e.Name -match 'USB|CH34|CH91|CP210|UART|JTAG')
        $list += [pscustomobject]@{ Port = $Matches[1]; Name = $e.Name; Usb = $isUsb }
      }
    }
  } catch {
    foreach ($p in [System.IO.Ports.SerialPort]::GetPortNames()) { $list += [pscustomobject]@{ Port = $p; Name = $p; Usb = $true } }
  }
  return ($list | Sort-Object Port -Unique)
}

function Select-Port([string]$given, [bool]$dry) {
  if ($given) { return $given }
  $all = @(Get-SerialPorts)
  $usb = @($all | Where-Object { $_.Usb })
  if ($usb.Count -eq 1) { Say "Found the board on $($usb[0].Port): $($usb[0].Name)" 'Green'; return $usb[0].Port }
  if ($usb.Count -gt 1) {
    Say 'Several USB serial ports found:'
    for ($i = 0; $i -lt $usb.Count; $i++) { Say ("  [{0}] {1}  {2}" -f ($i + 1), $usb[$i].Port, $usb[$i].Name) }
    if ($dry) { Say "Dry run: would ask which one; using $($usb[0].Port)" 'Yellow'; return $usb[0].Port }
    $a = Read-Host "Which one is the $Board? Enter the number (or a port name like COM7)"
    if ($a -match '^\d+$' -and [int]$a -ge 1 -and [int]$a -le $usb.Count) { return $usb[[int]$a - 1].Port }
    if ($a) { return $a.Trim() }
    throw 'no port chosen'
  }
  if ($all.Count -gt 0) { Say ('Serial ports (none look like USB): ' + (($all | ForEach-Object { $_.Port }) -join ', ')) 'Yellow' }
  if ($dry) { Say 'Dry run: no USB serial port found; continuing with COM?' 'Yellow'; return 'COM?' }
  throw "no USB serial port found. Plug in the $Board with a data USB cable (not a charge-only cable). If Device Manager shows an unknown device, install the CH340 or CP210x driver. Then run this again, or add -Port COMx."
}

function Get-Esptool([string]$cache) {
  if ($env:WS_ESPTOOL) { return ,@($env:WS_ESPTOOL) }
  $dir = Join-Path $cache 'esptool'
  $exeName = 'esptool.exe'; $plat = 'windows-amd64'
  if ($IsLinux) { $exeName = 'esptool'; $plat = 'linux-amd64'; if ((uname -m) -match 'aarch64|arm64') { $plat = 'linux-aarch64' } }
  if ($IsMacOS) { $exeName = 'esptool'; $plat = 'macos-amd64'; if ((uname -m) -match 'arm64') { $plat = 'macos-arm64' } }
  $found = Get-ChildItem -Path $dir -Recurse -Filter $exeName -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $found) {
    $tag = $EsptoolFallbackTag
    try {
      $rel = Invoke-RestMethod -Uri 'https://api.github.com/repos/espressif/esptool/releases/latest' -UseBasicParsing -Headers @{ 'User-Agent' = 'SedgefieldWind-installer' }
      if ($rel.tag_name) { $tag = $rel.tag_name }
    } catch { Say "GitHub API not reachable; using esptool $tag" 'Yellow' }
    $ext = 'zip'; if ($plat -notlike 'windows*') { $ext = 'tar.gz' }
    $name = "esptool-$tag-$plat.$ext"
    $url = "https://github.com/espressif/esptool/releases/download/$tag/$name"
    Say "Downloading the standalone esptool $tag (about 65 MB, only the first time)..."
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $arc = Join-Path $dir $name
    Get-Url $url $arc
    if ($ext -eq 'zip') { Expand-Archive -Path $arc -DestinationPath $dir -Force } else { tar -xzf $arc -C $dir }
    Remove-Item $arc -Force
    $found = Get-ChildItem -Path $dir -Recurse -Filter $exeName -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $found) { throw "esptool was downloaded but $exeName was not found in it" }
    if (-not $IsWindows -and ($IsLinux -or $IsMacOS)) { chmod +x $found.FullName }
  }
  return ,@($found.FullName)
}

function Invoke-Esptool([string[]]$cmd, [string[]]$espArgs) {
  $exe = $cmd[0]; $pre = @(); if ($cmd.Count -gt 1) { $pre = $cmd[1..($cmd.Count - 1)] }
  & $exe @($pre + $espArgs)
  return $LASTEXITCODE
}

# ---------------------------------------------------------------- main
function Invoke-Main {
  $givenPort = $Port; if (-not $givenPort -and $env:WS_PORT) { $givenPort = $env:WS_PORT }
  $relTag = $Tag; if ($env:WS_TAG) { $relTag = $env:WS_TAG }
  $upd = [bool]$Update -or ($env:WS_UPDATE -eq '1')
  $dry = [bool]$DryRun -or ($env:WS_DRYRUN -eq '1')
  $noAsk = [bool]$Yes -or ($env:WS_YES -eq '1'); $gsm = $false
  $b = $Baud; if ($b -le 0) { $b = $DefBaud }
  try { [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12 } catch { Write-Verbose 'TLS 1.2 could not be forced' }

  $modeText = 'FRESH INSTALL (erases settings and history)'; if ($upd) { $modeText = 'firmware UPDATE (keeps settings and history)' }
  Say "Sedgefield Wind installer for the $Board ($Chip) - $modeText" 'Cyan'
  if ($dry) { Say 'DRY RUN: everything except erasing / writing the board' 'Yellow' }

  $cacheRoot = $env:LOCALAPPDATA; if (-not $cacheRoot) { $cacheRoot = [IO.Path]::GetTempPath() }
  $cache = Join-Path $cacheRoot 'SedgefieldWind'
  $work = Join-Path $cache ($Repo -replace '/', '_')
  New-Item -ItemType Directory -Force -Path $work | Out-Null

  Step "Downloading the firmware ($relTag release of $Repo)"
  $base = "https://github.com/$Repo/releases/latest/download"
  if ($relTag -ne 'latest') { $base = "https://github.com/$Repo/releases/download/$relTag" }
  $plan = Get-Plan $upd $gsm
  $sums = Join-Path $work 'SHA256SUMS.txt'
  Get-Url "$base/SHA256SUMS.txt" $sums
  $sumText = Get-Content $sums -Raw
  foreach ($p in $plan.Parts) {
    $f = Join-Path $work $p.File
    Get-Url "$base/$($p.File)" $f
    $h = (Get-FileHash -Algorithm SHA256 -Path $f).Hash.ToLower()
    $m = [regex]::Match($sumText, '(?im)^([0-9a-f]{64})\s+\*?' + [regex]::Escape($p.File) + '\s*$')
    if (-not $m.Success) { throw "$($p.File) is not listed in SHA256SUMS.txt" }
    if ($m.Groups[1].Value.ToLower() -ne $h) { throw "checksum mismatch for $($p.File); delete $work and try again" }
    Say ("  {0}  {1:N0} bytes  sha256 OK" -f $p.File, (Get-Item $f).Length) 'Green'
  }

  Step 'Getting esptool'
  $esp = Get-Esptool $cache
  $prevEap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  $verOut = (& $esp[0] @($esp | Select-Object -Skip 1) version 2>&1 | Out-String)
  $ErrorActionPreference = $prevEap
  if ($LASTEXITCODE -ne 0) { throw "esptool does not run: $verOut" }
  $major = 4; if ($verOut -match 'v?(\d+)\.\d+') { $major = [int]$Matches[1] }
  Say ("  " + ($verOut.Trim() -split "\r?\n" | Select-Object -Last 1))
  $erase = 'erase_flash'; $write = 'write_flash'
  if ($major -ge 5) { $erase = 'erase-flash'; $write = 'write-flash' }

  Step 'Finding the board'
  $usePort = Select-Port $givenPort $dry

  $common = @('--chip', $Chip, '--port', $usePort, '--baud', "$b")
  $wargs = @($common + @($write) + $plan.FlashArgs)
  foreach ($p in $plan.Parts) { $wargs += @($p.Offset, (Join-Path $work $p.File)) }

  Step 'Flashing'
  if (-not $upd -and -not $dry -and -not $noAsk) {
    Say "This ERASES the $Board on $usePort, including any saved settings and history." 'Yellow'
    Say 'To update a station that is already running, use -Update instead (see the top of this script).' 'Yellow'
    $a = Read-Host 'Type YES to continue'
    if ($a -ne 'YES') { Say 'Cancelled, nothing was written.'; return }
  }
  if ($dry) {
    if (-not $upd) { Say ('  would run: esptool ' + (($common + @($erase)) -join ' ')) }
    Say ('  would run: esptool ' + ($wargs -join ' '))
    Say 'Dry run finished: downloads, checksums, esptool and port detection all OK.' 'Green'
    return
  }
  if (-not $upd) {
    Say "Erasing the flash (about 10-20 s)..."
    if ((Invoke-Esptool $esp ($common + @($erase))) -ne 0) { throw "erase failed. Check the cable and port, or hold the BOOT button while it connects, then try again." }
  }
  Say 'Writing and verifying...'
  if ((Invoke-Esptool $esp $wargs) -ne 0) { throw "write failed. Check the cable and port, or hold the BOOT button while it connects, then try again." }
  Say 'Written and verified (esptool checked the flash hash).' 'Green'

  Step 'Done - next steps'
  if ($upd) {
    Say 'The station restarts with the new firmware; settings and history are kept.'
    Say 'Open the dashboard as usual (http://192.168.4.1 on its hotspot, or http://weather.local).'
  } else {
    Say '1. On your phone or laptop, join the Wi-Fi hotspot  Sedgefield-Wind  (password  changeme123 ).'
    Say '2. Open  http://192.168.4.1  (the sign-in page may pop up by itself).'
    Say '3. Admin sign in with  changeme123 , then change the admin and hotspot passwords in Settings,'
    Say '   and add your home / phone Wi-Fi under Settings > Wi-Fi if you want internet (forecast, alerts).'
  }
  Say ''
  Say 'Wiring (ESP32-C6): WR-01 TX -> GPIO20, WR-01 RX -> GPIO19, ALM -> GPIO18 (optional), GND -> GND.'
  Say 'Never put 12 V or 19 V on the board 5V/VIN pin: a higher-voltage supply goes ONLY to WR-01 V+.' 'Yellow'
}

try { Invoke-Main } catch { Write-Host ''; Write-Host ('ERROR: ' + $_.Exception.Message) -ForegroundColor Red }
