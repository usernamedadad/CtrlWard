$ErrorActionPreference="Stop"
New-Item -Type Directory -Force bin/sdk | Out-Null
function Get-VerifiedDependency($url,$dest,$hash) {
    Invoke-WebRequest -UseBasicParsing $url -OutFile $dest
    if((Get-FileHash $dest).Hash -ne $hash){throw 'Dependency hash mismatch'}
}
Get-VerifiedDependency https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg bin/sdk/web.zip EF128016DD1E51C59178C827ED5B8AA3322C57AFA8675D930F8109505542AD74
Get-VerifiedDependency https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp bin/sdk/json.hpp 9BEA4C8066EF4A1C206B2BE5A36302F8926F7FDC6087AF5D20B417D0CF103EA6
Expand-Archive bin/sdk/web.zip bin/sdk -Force
