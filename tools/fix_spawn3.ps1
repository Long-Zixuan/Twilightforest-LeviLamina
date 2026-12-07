$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\WorldGen.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

# 1) 结构体加尝试计数
$t = $t.Replace("    bool        lich = false;`r`n};", "    bool        lich = false;`r`n    int         attempts = 0;`r`n};")

# 2) 用「向上找空气 + 有限重试」替换原来的一刀切检查
$old = @'
        // concrete / not loaded yet: retry once on a later tick
        if (!src.getBlock(pos).isAir() || !src.getBlock(BlockPos{request.x, request.y + 1, request.z}).isAir()) {
            gPendingBossSpawns.push_back(request);
            continue;
        }
'@
$new = @'
        // The requested spot can still be inside the structure (or the chunk may
        // not be loaded yet). Look upwards for open space, then retry a limited
        // number of times before giving up.
        BlockPos spawnPos = pos;
        bool     open     = false;
        for (int dy = 0; dy <= 8; ++dy) {
            BlockPos const probe{request.x, request.y + dy, request.z};
            if (src.getBlock(probe).isAir() && src.getBlock(BlockPos{request.x, request.y + dy + 1, request.z}).isAir()) {
                spawnPos = probe;
                open     = true;
                break;
            }
        }

        if (!open) {
            ++request.attempts;
            if (request.attempts <= 40) {
                gPendingBossSpawns.push_back(request);
            } else {
                TwilightForest::getInstance().getSelf().getLogger().warn(
                    "boss spawn gave up at {} {} {}",
                    request.x,
                    request.y,
                    request.z
                );
            }
            continue;
        }
'@
if ($t.Contains($old)) { $t = $t.Replace($old, $new); Write-Host "flush relaxed" } else { Write-Host "FLUSH ANCHOR MISSING" }

# 3) 用 spawnPos 生成
$t = $t.Replace('        Vec3 const spawnPos{static_cast<float>(request.x) + 0.5f, static_cast<float>(request.y), static_cast<float>(request.z) + 0.5f};
        spawnBossNow(level, *dimension, spawnPos, request.lich);',
'        Vec3 const where{static_cast<float>(spawnPos.x) + 0.5f, static_cast<float>(spawnPos.y), static_cast<float>(spawnPos.z) + 0.5f};
        spawnBossNow(level, *dimension, where, request.lich);')

[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))
Write-Host ("where: " + $t.Contains('spawnBossNow(level, *dimension, where'))
xmake 2>&1 | Select-String -Pattern "error|build ok" | Select-Object -First 10