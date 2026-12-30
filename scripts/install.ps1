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

Write-Host 'Fetching latest CtrlWard release...' -ForegroundColor Cyan
$headers = @{ 'User-Agent' = 'CtrlWard-Installer'; 'Accept' = 'application/vnd.github+json' }
$rel = Invoke-RestMethod -Uri 'https://api.github.com/repos/usernamedadad/CtrlWard/releases/latest' -Headers $headers -TimeoutSec 20
$msiAsset = $rel.assets | Where-Object { $_.name -eq 'CtrlWard-x64.msi' } | Select-Object -First 1
$shaAsset = $rel.assets | Where-Object { $_.name -eq 'SHA256.txt' } | Select-Object -First 1
if (-not $msiAsset -or -not (Test-TrustedUrl $msiAsset.browser_download_url)) {
  throw 'Could not find a trusted CtrlWard-x64.msi asset in the latest release.'
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ('CtrlWard-install-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp -Force | Out-Null

try {
  $msiPath = Join-Path $tmp 'CtrlWard-x64.msi'
  Write-Host "Downloading CtrlWard $($rel.tag_name)..." -ForegroundColor Cyan
  Invoke-WebRequest -UseBasicParsing -Uri $msiAsset.browser_download_url -OutFile $msiPath -TimeoutSec 120

  if ($shaAsset -and (Test-TrustedUrl $shaAsset.browser_download_url)) {
    $shaPath = Join-Path $tmp 'SHA256.txt'
    Invoke-WebRequest -UseBasicParsing -Uri $shaAsset.browser_download_url -OutFile $shaPath -TimeoutSec 30
    $shaText = Get-Content -LiteralPath $shaPath -Raw
    $expected = $null
    foreach ($line in ($shaText -split "`r?`n")) {
      if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?CtrlWard-x64\.msi\s*$') {
        $expected = $Matches[1].ToLowerInvariant()
        break
      }
    }
    if (-not $expected) { throw 'Could not find CtrlWard-x64.msi entry in SHA256.txt.' }
    $actual = Get-Sha256Hex $msiPath
    if ($actual -ne $expected) { throw "SHA-256 mismatch (expected $expected, got $actual)." }
    Write-Host 'SHA-256 verified.' -ForegroundColor Green
  }

  Get-Process -Name 'CtrlWard' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  Start-Sleep -Milliseconds 300

  Write-Host 'Installing CtrlWard...' -ForegroundColor Cyan
  $proc = Start-Process -FilePath 'msiexec.exe' -ArgumentList @('/i', "`"$msiPath`"", '/qn', '/norestart') -Wait -PassThru
  if ($proc.ExitCode -ne 0 -and $proc.ExitCode -ne 3010) {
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
