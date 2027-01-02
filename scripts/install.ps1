$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

function Test-TrustedUrl([string]$Url) {
  try {
    $u = [Uri]$Url
    if ($u.Scheme -ne 'https') { return $false }
    $h = $u.Host.ToLowerInvariant()
    return $h -eq 'github.com' -or $h -eq 'api.github.com' -or $h.EndsWith('.githubusercontent.com')
  } catch { return $false }
}

function Get-Sha256Hex([string]$Path) {
  $sha = [Security.Cryptography.SHA256]::Create()
  $fs = [IO.File]::OpenRead($Path)
  try {
    $bytes = $sha.ComputeHash($fs)
    return ([BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant()
  } finally {
    $fs.Dispose()
    $sha.Dispose()
  }
}

function Invoke-ApiWithRetry([string]$Url, [hashtable]$Headers, [int]$Attempts = 4) {
  for ($i = 1; $i -le $Attempts; $i++) {
    try {
      return Invoke-RestMethod -Uri $Url -Headers $Headers -TimeoutSec 20
    } catch {
      if ($i -ge $Attempts) { throw }
      Write-Host "Retrying GitHub API ($i/$Attempts)..." -ForegroundColor Yellow
      Start-Sleep -Seconds 2
    }
  }
}

function Download-WithRetry([string]$Url, [string]$OutFile, [int]$Attempts = 5) {
  if (-not (Test-TrustedUrl $Url)) { throw "Untrusted download URL: $Url" }
  $curl = Join-Path $env:SystemRoot 'System32\curl.exe'
  if (Test-Path -LiteralPath $curl) {
    & $curl -fSL --retry $Attempts --retry-delay 2 --retry-all-errors --connect-timeout 15 --max-time 180 -C - -A 'CtrlWard-Installer' -o $OutFile $Url
    if ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $OutFile)) { return }
    Remove-Item -LiteralPath $OutFile -Force -ErrorAction SilentlyContinue
  }
  for ($i = 1; $i -le $Attempts; $i++) {
    try {
      Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $OutFile -TimeoutSec 120
      return
    } catch {
      if ($i -ge $Attempts) { throw }
      Write-Host "Download interrupted, retrying ($i/$Attempts)..." -ForegroundColor Yellow
      Start-Sleep -Seconds 2
    }
  }
}

Write-Host 'Fetching latest CtrlWard release...' -ForegroundColor Cyan
$headers = @{ 'User-Agent' = 'CtrlWard-Installer'; 'Accept' = 'application/vnd.github+json' }
$rel = Invoke-ApiWithRetry 'https://api.github.com/repos/usernamedadad/CtrlWard/releases/latest' $headers
$msiAsset = $rel.assets | Where-Object { $_.name -eq 'CtrlWard-x64.msi' } | Select-Object -First 1
$shaAsset = $rel.assets | Where-Object { $_.name -eq 'SHA256.txt' } | Select-Object -First 1
if (-not $msiAsset -or -not (Test-TrustedUrl $msiAsset.browser_download_url)) {
  throw 'Could not find a trusted CtrlWard-x64.msi asset in the latest release.'
}

if (-not $shaAsset -or -not (Test-TrustedUrl $shaAsset.browser_download_url)) {
  throw 'Could not find a trusted SHA256.txt in the latest release.'
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ('CtrlWard-install-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp -Force | Out-Null

try {
  $msiPath = Join-Path $tmp 'CtrlWard-x64.msi'
  Write-Host "Downloading CtrlWard $($rel.tag_name)..." -ForegroundColor Cyan
  Download-WithRetry $msiAsset.browser_download_url $msiPath

  $shaPath = Join-Path $tmp 'SHA256.txt'
  Download-WithRetry $shaAsset.browser_download_url $shaPath
  $shaText = Get-Content -LiteralPath $shaPath -Raw
  $expected = $null
  foreach ($line in ($shaText -split "`r?`n")) {
    if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?CtrlWard-x64\.msi\s*$') {
      if ($expected) { throw 'Duplicate CtrlWard-x64.msi entry in SHA256.txt.' }
      $expected = $Matches[1].ToLowerInvariant()
    }
  }
  if (-not $expected) { throw 'Could not find CtrlWard-x64.msi entry in SHA256.txt.' }
  $actual = Get-Sha256Hex $msiPath
  if ($actual -ne $expected) { throw "SHA-256 mismatch (expected $expected, got $actual)." }
  Write-Host 'SHA-256 verified.' -ForegroundColor Green

  $applyGate = $null
  if ([System.Threading.Mutex]::TryOpenExisting('Local\CtrlWard.ApplyUpdate', [ref]$applyGate)) {
    $applyGate.Dispose()
    throw 'CtrlWard is already applying an update. Please wait for it to finish and retry.'
  }

  $running = Get-Process -Name 'CtrlWard' -ErrorAction SilentlyContinue
  if ($running) {
    $running | Stop-Process -Force -ErrorAction SilentlyContinue
    try { $running | Wait-Process -Timeout 10 -ErrorAction Stop } catch {}
    if (Get-Process -Name 'CtrlWard' -ErrorAction SilentlyContinue) {
      throw 'CtrlWard is still running (possibly elevated). Please close CtrlWard manually and run the installer again.'
    }
  }
  Start-Sleep -Milliseconds 300

  Write-Host 'Installing CtrlWard...' -ForegroundColor Cyan
  $proc = Start-Process -FilePath 'msiexec.exe' -ArgumentList @('/i', "`"$msiPath`"", '/qn', '/norestart') -Wait -PassThru
  if ($proc.ExitCode -eq 3010) {
    Write-Host "CtrlWard $($rel.tag_name) update staged, but Windows requires a reboot before launching the new version." -ForegroundColor Yellow
    return
  }
  if ($proc.ExitCode -ne 0) {
    throw "Installer exited with code $($proc.ExitCode)."
  }

  $exe = Join-Path $env:LOCALAPPDATA 'Programs\CtrlWard\CtrlWard.exe'
  if (Test-Path -LiteralPath $exe) {
    Start-Process -FilePath $exe
    Write-Host "CtrlWard $($rel.tag_name) installed and launched!" -ForegroundColor Green
  } else {
    Write-Host "CtrlWard $($rel.tag_name) installed. Launch it from the Start Menu." -ForegroundColor Green
  }
} finally {
  if (Test-Path -LiteralPath $tmp) {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
  }
}
