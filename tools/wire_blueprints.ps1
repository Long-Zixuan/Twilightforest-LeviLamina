$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\WorldGen.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

function Replace-Func([string]$text, [string]$startMarker, [string]$spawnMarker, [string]$newBody) {
    $s = $text.IndexOf($startMarker)
    if ($s -lt 0) { throw "start not found: $startMarker" }
    $sp = $text.IndexOf($spawnMarker, $s)
    if ($sp -lt 0) { throw "spawn not found: $spawnMarker" }
    $e = $text.IndexOf("`n}", $sp)
    if ($e -lt 0) { throw "end not found" }
    return $text.Substring(0, $s) + $newBody + $text.Substring($e + 2)
}

$courtyard = @'
void buildNagaCourtyard(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    flattenArea(src, cx, cz, 18, groundY, 10, 4);
    placeBlueprint(src, b, cx, cz, groundY, blueprints::kNagaCourtyard);
    spawnBoss(dim, src, cx, groundY + 1, cz, "twilightforest:naga");
}
'@

$tower = @'
void buildLichTower(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    flattenArea(src, cx, cz, 12, groundY, 34, 4);
    placeBlueprint(src, b, cx, cz, groundY, blueprints::kLichTower);
    spawnBoss(dim, src, cx, groundY + 26, cz, "twilightforest:lich");
}
'@

$t = Replace-Func $t 'void buildNagaCourtyard(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {' 'spawnBoss(dim, src, cx, groundY + 1, cz, "twilightforest:naga");' $courtyard
$t = Replace-Func $t 'void buildLichTower(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {' 'spawnBoss(dim, src, cx, groundY + H - 2, cz, "twilightforest:lich");' $tower

# blueprint stamper, inserted before the courtyard builder
$stamper = @'
void placeBlueprint(BlockSource& src, Blocks const& b, int cx, int cz, int groundY, std::string_view text) {
    Block const* stone = blockById("minecraft:stone_bricks");
    Block const* mossy = blockById("minecraft:mossy_stone_bricks");
    Block const* hedge = blockById("twilightforest:canopy_leaves");
    Block const* log   = blockById("twilightforest:twilight_oak_log");
    Block const* air   = b.air;

    std::vector<std::string> layerRows;
    int                      layerIndex = 0;

    auto flushLayer = [&]() {
        if (layerRows.empty()) {
            return;
        }
        int const d = static_cast<int>(layerRows.size());
        int const w = static_cast<int>(layerRows[0].size());
        for (int z = 0; z < d; ++z) {
            std::string const& row = layerRows[z];
            for (int x = 0; x < w && x < static_cast<int>(row.size()); ++x) {
                char const ch = row[x];
                Block const* blk = nullptr;
                switch (ch) {
                case '#':
                    blk = stone;
                    break;
                case 'M':
                    blk = mossy;
                    break;
                case 'H':
                    blk = hedge;
                    break;
                case 'L':
                    blk = log;
                    break;
                case 'A':
                    blk = air;
                    break;
                default:
                    continue;
                }
                if (blk == nullptr) {
                    continue;
                }
                put(src, cx + x - w / 2, groundY + layerIndex, cz + z - d / 2, blk);
            }
        }
        layerRows.clear();
        ++layerIndex;
    };

    std::string line;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            if (line == "==") {
                flushLayer();
            } else if (!line.empty()) {
                layerRows.push_back(line);
            }
            line.clear();
        } else if (text[i] != '\r') {
            line.push_back(text[i]);
        }
    }
    flushLayer();
}

void buildNagaCourtyard(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
'@

$anchor = 'void buildNagaCourtyard(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {'
$t = $t.Replace($anchor, $stamper)

if (-not $t.Contains('#include "mod/Blueprints.h"')) {
    $t = $t.Replace('#include "mod/PortalLogic.h"', '#include "mod/Blueprints.h"
#include "mod/PortalLogic.h"')
}
if (-not $t.Contains('#include <string>')) { throw "string include missing" }

[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "blueprint placement wired"
