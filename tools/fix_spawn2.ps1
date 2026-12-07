$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\WorldGen.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

# 1) 把「立即生成」抽成公共函数，flush 和调试命令都用它
$anchor = 'void flushPendingBossSpawns(Level& level) {'
$helper = @'
bool spawnBossNow(Level& level, Dimension& dimension, Vec3 const& pos, bool lich) {
    BlockSource& src = dimension.getBlockSourceFromMainChunkSource();

    ActorDefinitionIdentifier const ident{std::string{lich ? "twilightforest:lich" : "twilightforest:naga"}};
    auto entity = level.getActorFactory().createSpawnedActor(ident, nullptr, pos, Vec2{0.0f, 0.0f});
    if (!entity) {
        TwilightForest::getInstance().getSelf().getLogger().warn(
            "boss spawn failed: createSpawnedActor returned null ({})",
            lich ? "lich" : "naga"
        );
        return false;
    }

    if (Actor* spawned = level.addEntity(src, std::move(entity)); spawned != nullptr) {
        bossai::registerBoss(spawned->getOrCreateUniqueID().rawID, lich ? bossai::Kind::Lich : bossai::Kind::Naga);
        TwilightForest::getInstance().getSelf().getLogger().info(
            "boss spawned: {} at {:.1f} {:.1f} {:.1f}",
            lich ? "lich" : "naga",
            pos.x,
            pos.y,
            pos.z
        );
        return true;
    }

    TwilightForest::getInstance().getSelf().getLogger().warn("boss spawn failed: addEntity returned null");
    return false;
}

void flushPendingBossSpawns(Level& level) {
'@
if ($t.Contains($anchor)) { $t = $t.Replace($anchor, $helper); Write-Host "helper added" } else { Write-Host "HELPER ANCHOR MISSING" }

# 2) flush 内部改用 spawnBossNow（顺便加日志）
$oldBody = @'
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
'@
$newBody = @'
        Vec3 const spawnPos{static_cast<float>(request.x) + 0.5f, static_cast<float>(request.y), static_cast<float>(request.z) + 0.5f};
        spawnBossNow(level, *dimension, spawnPos, request.lich);
'@
if ($t.Contains($oldBody)) { $t = $t.Replace($oldBody, $newBody); Write-Host "flush body replaced" } else { Write-Host "FLUSH BODY MISSING" }

# 3) 加日志：队列里有几条
$t = $t.Replace('    std::vector<PendingBossSpawn> pending;
    pending.swap(gPendingBossSpawns);',
'    std::vector<PendingBossSpawn> pending;
    pending.swap(gPendingBossSpawns);
    TwilightForest::getInstance().getSelf().getLogger().info("flushing {} pending boss spawn(s)", pending.size());')

if (-not $t.Contains('mod/TwilightForest.h')) {
    $t = $t.Replace('#include "mod/BossAI.h"', '#include "mod/BossAI.h"
#include "mod/TwilightForest.h"')
}
[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))

# 4) 头文件声明
$h = (Resolve-Path src\mod\WorldGen.h).Path
$th = [System.IO.File]::ReadAllText($h, [System.Text.Encoding]::UTF8)
if (-not $th.Contains('spawnBossNow')) {
    $th = $th.Replace('void flushPendingBossSpawns(Level& level);',
'void flushPendingBossSpawns(Level& level);

// 立刻生成一个 BOSS（调试命令用）
bool spawnBossNow(Level& level, Dimension& dimension, Vec3 const& pos, bool lich);')
}
if (-not $th.Contains('class Dimension;')) { $th = $th.Replace('class Level;', "class Level;
class Dimension;") }
if (-not $th.Contains('Vec3.h')) { $th = $th.Replace('#include <optional>', "#include " + [char]34 + "mc/deps/core/math/Vec3.h" + [char]34 + "
#include <optional>") }
[System.IO.File]::WriteAllText($h, $th, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "header updated"
