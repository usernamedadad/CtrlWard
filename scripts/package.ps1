$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
if (!(Test-Path bin/sdk/wix/candle.exe)) {
  Invoke-WebRequest -UseBasicParsing https://github.com/wixtoolset/wix3/releases/download/wix3141rtm/wix314-binaries.zip -OutFile bin/sdk/wix.zip
  if ((Get-FileHash bin/sdk/wix.zip).Hash -ne '6AC824E1642D6F7277D0ED7EA09411A508F6116BA6FAE0AA5F2C7DAA2FF43D31'){throw 'WiX checksum'}
  Expand-Archive bin/sdk/wix.zip bin/sdk/wix -Force
}
$ver = ([xml](Get-Content -LiteralPath "$PSScriptRoot/setup.wxs")).Wix.Product.Version
$dest="dist/v$ver"
New-Item -ItemType Directory -Force $dest | Out-Null
# Fresh staging prevents removed assets and local design notes leaking into releases.
$work = Join-Path "$root/bin" ("pack-" + [guid]::NewGuid().ToString("N"))
try {
  $stage = Join-Path $work "app"
  $src = Join-Path $work "src"
  New-Item -ItemType Directory -Path "$stage/extension","$src/tests" -Force | Out-Null
  Copy-Item bin/release/CtrlWard.exe,README.md,README.zh-CN.md,LICENSE,THIRD-PARTY.txt -Destination $stage
  Copy-Item bin/sdk/LICENSE.txt -Destination "$stage/WebView2-LICENSE.txt"
  Copy-Item bin/sdk/NOTICE.txt -Destination "$stage/WebView2-NOTICE.txt"
  Copy-Item extension/* -Destination "$stage/extension/" -Recurse -Force
  Compress-Archive -Force -Path "$stage/*" -DestinationPath "$dest/CtrlWard-portable.zip"
  Compress-Archive -Force -Path extension,LICENSE,THIRD-PARTY.txt -DestinationPath "$dest/CtrlWard-extension.zip"
  Copy-Item make.cmd,README.md,README.zh-CN.md,LICENSE,THIRD-PARTY.txt,.gitignore -Destination $src
  Copy-Item src,scripts,assets,extension -Destination $src -Recurse -Force
  Copy-Item tests/*.py,tests/*.cpp,tests/*.js -Destination "$src/tests"
  Compress-Archive -Path "$src/*" -DestinationPath "$dest/CtrlWard-source.zip" -Force
  & bin/sdk/wix/candle.exe -nologo -arch x64 "-dStageDir=$stage" -out "$work/ward.wixobj" scripts/setup.wxs
  if($LASTEXITCODE){throw 'candle failed'}
  & bin/sdk/wix/light.exe -nologo -sval -spdb -out "$dest/CtrlWard-x64.msi" "$work/ward.wixobj"
  if($LASTEXITCODE){throw 'light failed'}
  Get-Item -LiteralPath "$dest/CtrlWard-portable.zip","$dest/CtrlWard-source.zip","$dest/CtrlWard-extension.zip","$dest/CtrlWard-x64.msi" | Get-FileHash | ForEach-Object { $_.Hash+'  '+[IO.Path]::GetFileName($_.Path) } | Set-Content "$dest/SHA256.txt" -Encoding ascii
} finally {
  if (Test-Path -LiteralPath $work) {
    $path = (Resolve-Path -LiteralPath $work).Path
    if ((Split-Path $path) -eq (Join-Path $root 'bin') -and (Split-Path $path -Leaf) -match '^pack-[a-f0-9]{32}$') {
      Remove-Item -LiteralPath $path -Recurse -Force
    }
  }
}
