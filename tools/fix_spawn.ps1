$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\WorldGen.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

# --- 1) spawnBoss 改为「排队」，避免在区块生成过程中直接 addEntity（那时实体不会被接受）
$oldSpawn = @'
void spawnBoss(Dimension& dim, BlockSource& src, int x, int y, int z, std::string_view id) {
    Level&                          level = src.getLevel();
    ActorDefinitionIdentifier const ident{std::string{id}};
    Vec3 const                      pos{static_cast<float>(x) + 0.5f, static_cast<float>(y), static_cast<float>(z) + 0.5f};

    auto entity = level.getActorFactory().createSpawnedActor(ident, nullptr, pos, Vec2{0.0f, 0.0f});
    if (entity) {
        if (Actor* spawned = level.addEntity(src, std::move(entity)); spawned != nullptr) {
            bool const isLich = id == "twilightforest:lich";
            bossai::registerBoss(spawned->getOrCreateUniqueID().rawID, isLich ? bossai::Kind::Lich : bossai::Kind::Naga);
        }
    }
}
'@

$newSpawn = @'
struct PendingBossSpawn {
    std::string dimensionId;
    int         x = 0;
    int         y = 0;
    int         z = 0;
    bool        lich = false;
};

std::vector<PendingBossSpawn> gPendingBossSpawns;

void spawnBoss(Dimension& dim, BlockSource& src, int x, int y, int z, std::string_view id) {
    // Chunk generation happens outside the normal actor lifecycle, so entities
    // added here are usually dropped. Queue them and spawn on the next level tick.
    PendingBossSpawn request{};
    request.dimensionId = "twilightforest:twilight_forest";
    request.x           = x;
    request.y           = y;
    request.z           = z;
    request.lich        = id == "twilightforest:lich";
    gPendingBossSpawns.push_back(request);

    (void)dim;
    (void)src;
}
'@

if ($t.Contains($oldSpawn)) { $t = $t.Replace($oldSpawn, $newSpawn); Write-Host "spawnBoss queued" } else { Write-Host "SPAWN ANCHOR MISSING" }

# --- 2) 在命名空间末尾（public 区）加 flush 函数
$anchor = 'std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower) {'
$flush = @'
// 处理排队中的 BOSS 生成（由 level tick 调用，此时区块已加载、实体可正常加入）
void flushPendingBossSpawns(Level& level) {
    if (gPendingBossSpawns.empty()) {
        return;
    }

    std::vector<PendingBossSpawn> pending;
    pending.swap(gPendingBossSpawns);

    for (auto const& request : pending) {
        auto dimension = level.getOrCreateDimension(request.dimensionId).lock();
        if (!dimension) {
            continue;
        }

        BlockSource& src = dimension->getBlockSourceFromMainChunkSource();
        BlockPos const pos{request.x, request.y, request.z};

        // concrete / not loaded yet: retry once on a later tick
        if (!src.getBlock(pos).isAir() || !src.getBlock(BlockPos{request.x, request.y + 1, request.z}).isAir()) {
            gPendingBossSpawns.push_back(request);
            continue;
        }

        ActorDefinitionIdentifier const ident{std::string{request.lich ? "twilightforest:lich" : "twilightforest:naga"}};
        Vec3 const spawnPos{static_cast<float>(request.x) + 0.5f, static_cast<float>(request.y), static_cast<float>(request.z) + 0.5f};

        auto entity = level.getActorFactory().createSpawnedActor(ident, nullptr, spawnPos, Vec2{0.0f, 0.0f});
        if (!entity) {
            continue;
        }
        if (Actor* spawned = level.addEntity(src, std::move(entity)); spawned != nullptr) {
            bossai::registerBoss(
                spawned->getOrCreateUniqueID().rawID,
                request.lich ? bossai::Kind::Lich : bossai::Kind::Naga
            );
        }
    }
}

std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower) {
'@
if ($t.Contains($anchor)) { $t = $t.Replace($anchor, $flush); Write-Host "flush added" } else { Write-Host "FLUSH ANCHOR MISSING" }

[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))

# --- 3) 头文件声明
$h = (Resolve-Path src\mod\WorldGen.h).Path
$th = [System.IO.File]::ReadAllText($h, [System.Text.Encoding]::UTF8)
if (-not $th.Contains('flushPendingBossSpawns')) {
    $th = $th.Replace('std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower);',
'std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower);

// 处理排队中的 BOSS 生成
void flushPendingBossSpawns(Level& level);')
}
if (-not $th.Contains('class Level;')) { $th = $th.Replace('#include <optional>', "#include <optional>

class Level;") }
[System.IO.File]::WriteAllText($h, $th, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "header updated"
