$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\WorldGen.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

if (-not $t.Contains('mod/TowerBlueprint.h')) {
    $t = $t.Replace('#include "mod/Blueprints.h"', '#include "mod/Blueprints.h"
#include "mod/TowerBlueprint.h"')
}

$t = $t.Replace(
"                case 'A':
                    blk = air;
                    break;",
"                case 'A':
                    blk = air;
                    break;
                case 'W':
                    blk = planks;
                    break;
                case 'F':
                    blk = fence;
                    break;
                case 'D':
                    blk = dirt;
                    break;")

$t = $t.Replace(
"    Block const* air   = b.air;

    std::vector<std::string> layerRows;",
"    Block const* air    = b.air;
    Block const* planks = blockById(`"twilightforest:twilight_oak_planks`");
    Block const* fence  = blockById(`"minecraft:oak_fence`");
    Block const* dirt   = blockById(`"minecraft:dirt`");

    std::vector<std::string> layerRows;")

$oldTower = @'
void buildLichTower(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    flattenArea(src, cx, cz, 12, groundY, 34, 4);
    placeBlueprint(src, b, cx, cz, groundY, blueprints::kLichTower);
    spawnBoss(dim, src, cx, groundY + 26, cz, "twilightforest:lich");
}
'@
$newTower = @'
void buildLichTower(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    // real twilight forest pieces: foyer + 4 slices + boss room + roof, stacked
    flattenArea(src, cx, cz, 20, groundY, 5, 6);
    placeBlueprint(src, b, cx, cz, groundY, blueprints::kLichTowerNbt);
    spawnBoss(dim, src, cx, groundY + 64, cz, "twilightforest:lich");
}
'@
if ($t.Contains($oldTower)) { $t = $t.Replace($oldTower, $newTower); Write-Host "tower switched to NBT" } else { Write-Host "TOWER ANCHOR MISSING" }

$t = $t.Replace(
'bool structureIsTower(int cellX, int cellZ) { return (hash64(cellX, cellZ, 0x51ull) & 1ull) == 1ull; }',
'bool structureIsTower(int cellX, int cellZ) { return (hash64(cellX, cellZ, 0x51ull) & 1ull) == 1ull; }

// 128-block cell index (floor division), shared by generation and /tffind
int cellIndexOf(int blockCoord) { return blockCoord >= 0 ? blockCoord / 128 : -((-blockCoord + 127) / 128); }')

$oldCell = @'
    int const cellX   = ((chunkX % kCellChunks) + kCellChunks) % kCellChunks == kCellChunks / 2
                            ? (chunkX - kCellChunks / 2) / kCellChunks
                            : chunkX / kCellChunks;
    int const cellZ   = ((chunkZ % kCellChunks) + kCellChunks) % kCellChunks == kCellChunks / 2
                            ? (chunkZ - kCellChunks / 2) / kCellChunks
                            : chunkZ / kCellChunks;
'@
$newCell = @'
    int const cellX = cellIndexOf(x);
    int const cellZ = cellIndexOf(z);
'@
if ($t.Contains($oldCell)) { $t = $t.Replace($oldCell, $newCell); Write-Host "cell math unified" } else { Write-Host "CELL ANCHOR MISSING" }

$t = $t.Replace(
'    int const baseCellX = fromX >= 0 ? fromX / cellSize : (fromX - cellSize + 1) / cellSize;
    int const baseCellZ = fromZ >= 0 ? fromZ / cellSize : (fromZ - cellSize + 1) / cellSize;',
'    int const baseCellX = cellIndexOf(fromX);
    int const baseCellZ = cellIndexOf(fromZ);')

$t = $t.Replace(
'                int const x = cellX * cellSize + 72;
                int const z = cellZ * cellSize + 72;',
'                int const x = cellX * 128 + 72;
                int const z = cellZ * 128 + 72;')

[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "patched"
