param(
  [int[]]$ExtraWardSkinIds = @()
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dst = Join-Path $root 'assets'
New-Item -ItemType Directory -Force -Path $dst | Out-Null

$ver = (Invoke-RestMethod 'https://ddragon.leagueoflegends.com/api/versions.json' -TimeoutSec 15)[0]
Write-Host "Syncing official Riot Data Dragon $ver + CommunityDragon assets..."

$map = @{
  'item_ward_green.png' = "https://ddragon.leagueoflegends.com/cdn/$ver/img/item/3340.png"
  'item_ward_red.png'   = "https://ddragon.leagueoflegends.com/cdn/$ver/img/item/2055.png"
  'item_ward_blue.png'  = "https://ddragon.leagueoflegends.com/cdn/$ver/img/item/3363.png"
  'item_oracle.png'     = "https://ddragon.leagueoflegends.com/cdn/$ver/img/item/3364.png"
  'spell_tp.png'        = "https://ddragon.leagueoflegends.com/cdn/$ver/img/spell/SummonerTeleport.png"
  'map_rift.png'        = "https://ddragon.leagueoflegends.com/cdn/$ver/img/map/map11.png"
  'mini_green.png'      = 'https://raw.communitydragon.org/latest/game/assets/ux/minimap/icons/minimap_ward_green_full.png'
  'mini_green_low.png'  = 'https://raw.communitydragon.org/latest/game/assets/ux/minimap/icons/minimap_ward_green_low.png'
  'mini_pink.png'       = 'https://raw.communitydragon.org/latest/game/assets/ux/minimap/icons/minimap_ward_pink_friendly.png'
  'ping_clear.png'      = 'https://raw.communitydragon.org/latest/game/assets/ux/minimap/pings/cleared.png'
  'skin_classic.png'    = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_0.png'
  'skin_bloodmoon.png'  = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_132.png'
  'skin_hextech.png'    = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_55.png'
  'skin_notward.png'    = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_56.png'
  'skin_bush.png'       = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_249.png'
  'skin_gamerporo.png'  = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_252.png'
  'skin_kitty.png'      = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_133.png'
  'skin_pizza.png'      = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_105.png'
  'skin_penguin.png'    = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_52.png'
  'skin_hotdog.png'     = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_137.png'
  'skin_kkoma.png'      = 'https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_87.png'
}

foreach ($k in $map.Keys) {
  Invoke-WebRequest -Uri $map[$k] -OutFile (Join-Path $dst $k) -TimeoutSec 20
  Write-Host "  [OK] $k"
}

foreach ($id in $ExtraWardSkinIds) {
  $u = "https://raw.communitydragon.org/latest/plugins/rcp-be-lol-game-data/global/default/content/src/leagueclient/wardskinimages/wardhero_$id.png"
  $out = Join-Path $dst "wardhero_$id.png"
  Invoke-WebRequest -Uri $u -OutFile $out -TimeoutSec 20
  Write-Host "  [OK] wardhero_$id.png"
}

Write-Host "Done."
