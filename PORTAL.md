# Twilight Forest (LeviLamina)


---

## 1. 原版逻辑（源码分析结论）

### 1.1 建造触发：`PlayerTickEvent.Post`
`twilightforest/events/ProgressionEvents.java`

```java
private void performProtectionAndPortalChecks(PlayerTickEvent.Post event) {
    if (!TFConfig.disablePortalCreation && player.tickCount % (!TFConfig.checkPortalPlacement ? 100 : 20) == 0) {
        if (world.getServer().getProfilePermissions(player.getGameProfile()) >= TFConfig.portalCreationPermission) {
            checkForPortalCreation(player, world, TFConfig.portalCreationPermission >= Commands.LEVEL_ADMINS ? 4.0F : 32.0F);
        }
    }
}
```

即：**玩家 tick 事件**里每 20 tick（`checkPortalPlacement = true` 时）扫描一次，
范围 32 格（仅管理员权限时缩到 4 格）。

### 1.2 催化条件
`checkForPortalCreation`：

- 世界必须是 `twilightforest:twilight_forest`、或原点是主世界（`TFConfig.originDimension`）、或允许在其它次元开门；
- 在玩家周围找 **掉落物实体 `ItemEntity`**，要求：
  - 物品在 `#twilightforest:portal/activator` 标签里 —— 默认就是 **钻石**（`Tags.Items.GEMS_DIAMOND`）；
  - 该实体所在方块的 `canFormPortal()` 成立（水，或已存在的单向门方块）；
  - **`entityItem.getOwner() == player`**（必须是这个玩家扔的）。

### 1.3 水池校验：`TFPortalBlock.recursivelyValidatePortal`
- 从掉落物所在水块开始**递归/深度优先**（4 个水平方向）；
- 每个水块的**下方必须是完整固体面**（`isFaceSturdy(UP)`）；
- 相邻方块只有两种合法情况：
  1. 还是水（且下方结实）→ 继续递归，计入 `blocksChecked[pos] = true`；
  2. 是 `#portal/edge`（草方块/泥土/耕地/土径等）且**其上方**是 `#portal/decoration`（草、蕨、竹子、甘蔗、枯木丛…）→ 记为边界 `false`；
  3. 其它 → 直接判定失败；
- `maxPortalSize` 默认 **64**，`MIN_PORTAL_SIZE = 4`；
- 校验通过且尺寸 ≥ 4 → 把 `blocksChecked` 中为 `true` 的水块全部替换成
  `twilightforest:twilight_portal`（`Block.UPDATE_CLIENTS`），并 `catalyst.getItem().shrink(1)`。

### 1.4 生成特效：`causeLightning`
`new LightningBolt(...)` + `bolt.setVisualOnly(destructive)`：
`TFConfig.destructivePortalLightning` 默认 `true` → **纯视觉闪电**（不劈人）。
另外还触发了 `TFAdvancements.MADE_TF_PORTAL`。

### 1.5 传送
- 方块实现 `Portal` 接口：
  - `entityInside()` → `entity.setAsInsidePortal(this, pos)`；
  - `getPortalTransitionTime()` → 由 gamerule 决定玩家站多久；
  - `getPortalDestination()` → 在 `twilight_forest` 与 `originDimension`（主世界）之间切换，
    坐标按 `DimensionType.getTeleportationScale` 缩放；返回 `TFTeleporter.createTransition(...)`。
- `TFTeleporter`：
  - `placeInExistingPortal()` 用 `TeleporterCache` + 200 格半径扫描已有门（找不到缓存就自己扫），
    再随机取门框边界点作为落点；
  - 找不到就 `createPosition() → makePortal()`：
    `findPortalCoords` 在 ±16 格内按 (x,y,z) 权重找最合适的点（依次尝试
    `isIdealForPortal` / `isOkayForPortal` / `isOkayForFallbackPortal`），
    最后 `makePortalAt()` 直接搭门：
    - 草地围一圈（12 块，与门同层）；
    - 四个门方块下方垫泥土；
    - 中间 2×2 放传送门方块；
    - 上方 5 格清空；
    - 周围撒 `#portal/generated_decoration` 里的随机花草。

### 1.6 方块与资源
- `TFPortalBlock extends HalfTransparentBlock implements LiquidBlockContainer, Portal`
  - 非碰撞（`getCollisionShape` 为空，单向门时才实体化）、`getFluidState` 返回水（让甘蔗不炸）；
  - `neighborChanged`：周围不再合法 → 播放破坏粒子并变回水；
  - `animateTick`：传送门粒子 + `PORTAL_WHOOSH` 音效；
  - 方块状态 `is_one_way`（`DISALLOW_RETURN`）。
- 模型 `models/block/twilight_portal.json`：**一张位于 y = 13/16 的水平面**，
  贴图键 `all = block/nether_portal`；
  单向门用 `twilight_portal_barrier.json`（`portal_barrier.png`，动画贴图）。
- 次元：`TFDimension.DIMENSION = twilightforest:twilight_forest`，维度类型定义在
  `data/twilightforest/dimension_type/twilight_forest_type.json`。

### 1.7 相关配置默认值（`TFConfig`）
| 配置 | 默认值 |
|---|---|
| `disablePortalCreation` | false |
| `checkPortalPlacement` | true |
| `portalCreationPermission` | 0（所有人） |
| `maxPortalSize` | 64 |
| `destructivePortalLightning` | true（视觉闪电） |
| `shouldReturnPortalBeUsable` | true |
| `originDimension` | `minecraft:overworld` |
| `allowPortalsInOtherDimensions` | false |

---

## 2. 移植到 LeviLamina 后的实现

### 2.1 Java → Bedrock/LL 对应表

| 暮色森林（Java） | 本移植（C++ / LeviLamina） |
|---|---|
| `PlayerTickEvent.Post` | `ll::event::world::ServerLevelTickEvent` + `Level::forEachPlayer`（自建 tick 计数） |
| `world.getEntitiesOfClass(ItemEntity.class, aabb)` | `Level::getRuntimeActorList()` 过滤 `ActorType::ItemEntity` |
| `ItemEntity.getItem().is(#portal/activator)` | `ItemActor::item().getTypeName() == "minecraft:diamond"` |
| `getOwner() == player` | **未实现**（基岩版掉落物不保留投掷者，见"已知差异"） |
| `level.getBlockState(pos)` | `BlockSource::getBlock(BlockPos)` + `Block::getTypeName()` |
| `level.setBlock(...)` | `BlockSource::setBlockAndRetainCompatibleBlockActor(pos, block, 3)` |
| `BlockTag PORTAL_POOL / EDGE / DECO` | `kWaterIds / kEdgeIds / kDecoIds` 名字表（`PortalLogic.cpp`） |
| `recursivelyValidatePortal()` | `validatePortal()`（同名同算法，含 64/4 限制） |
| `TFTeleporter.makePortalAt()` | `makePortalAt()`（草地圈 + 垫土 + 2×2 门 + 清空 + 随机装饰） |
| `LightningBolt` | `Level::playSound(LevelSoundEvent::Thunder)` + `spawnParticleEffect(basic_flame_particle)` |
| `entity.setAsInsidePortal()` | 每 tick 判断脚下方块是否为传送门，累计 40 tick 后传送 |
| `getPortalDestination()` + `DimensionTransition` | `Level::requestPlayerChangeDimension(ChangeDimensionRequest&&)` |
| `TFDimension.DIMENSION_KEY` | `DimensionManager::tryGetDimensionType("twilightforest:twilight_forest")` |
| `Level.getServer().getLevel(key)` | `Level::getOrCreateDimension(DimensionType)` |
| 方块 / 贴图 / 模型 | 行为包 `behavior/blocks/twilight_portal.json` + 资源包 |
| 次元定义 | 行为包 `behavior/dimensions/twilight_forest.json` |

### 2.2 用到的 LeviLamina / Bedrock 接口
```cpp
ll::event::EventBus::getInstance().emplaceListener<ll::event::world::ServerLevelTickEvent>(...);
ll::service::getLevel();                       // optional_ref<Level>
level.forEachPlayer(std::function<bool(Player&)>);
level.getRuntimeActorList();                   // std::vector<Actor*>
level.getDimensionManager().tryGetDimensionType("twilightforest:twilight_forest");
level.getOrCreateDimension(dimType).lock();    // WeakRef<Dimension> -> shared_ptr
level.requestPlayerChangeDimension(player, std::move(ChangeDimensionRequest{...}));
player.getDimension();  player.getDimensionId();  player.getPosition();  player.getUuid();
dim.getBlockSourceFromMainChunkSource();       // BlockSource&
src.getBlock(pos); src.getChunkAt(pos); src.setBlockAndRetainCompatibleBlockActor(pos, block, 3);
BlockTypeRegistry::get().lookupByName(HashedString{"..."});
BlockTypeRegistry::get().getDefaultBlockState(HashedString{"..."});
itemActor->item().getTypeName();  itemActor->remove();
```

### 2.3 逐条对应的移植逻辑
1. **每 tick**：`ServerLevelTickEvent` → 对每个玩家 `onPlayerTick()`
   - 每 20 tick 执行一次 `tryCreateFromItems()`：找周围 32 格内的 `minecraft:diamond` 掉落物，
     且掉落物所在方块是水 → `tryCreatePortal()`；
   - 每 tick 执行 `handlePortalTravel()`。
2. **`tryCreatePortal()`**：水 + 下方结实 → `validatePortal()` 递归校验（≥4 块、≤64 块）
   → 视觉闪电（雷声 + 火焰粒子）→ 所有水池方块替换为 `twilightforest:twilight_portal`
   → 删除那颗钻石掉落物。
3. **`handlePortalTravel()`**：玩家脚下是传送门 → 累计 40 tick → `teleportPlayer()`；
   传送后给 100 tick 冷却，避免立刻被吸回。
4. **`teleportPlayer()`**：
   - 当前在暮色次元 → 去主世界；否则 → 去 `twilightforest:twilight_forest`；
   - 目标次元不存在（行为包没生效）→ 打日志并放弃；
   - 目标在暮色次元 → 先 `ensureFlatTerrain()` 铺好地层（**先铺地，再传送**，防止掉虚空）；
   - `findExistingPortal()` 在 ±16 格内找已有的门；主世界没有就 `makePortalAt()` 现搭一个；
   - 组装 `ChangeDimensionRequest` 并提交，落点 = 门方块正中央。

---


## 3. 行为包 / 资源包

```
behavior/                              行为包（BP）
├── manifest.json
├── blocks/twilight_portal.json        # 自定义方块 twilightforest:twilight_portal
└── dimensions/twilight_forest.json    # 次元定义

resources/                             资源包（RP）
├── manifest.json
├── models/blocks/twilight_portal.geo.json   # y=12.9~13 的水平面（对应 Java 的 13/16）
└── textures/
    ├── terrain_texture.json
    └── blocks/
        ├── twilight_portal.png     <- 移植自 TF: textures/block/portal_gradient.png
        └── portal_barrier.png      <- 移植自 TF: textures/block/portal_barrier.png（单向门屏障）
```

- 方块 `minecraft:material_instances` 用 `blend`（半透明）、`collision_box: false`、
  `light_emission: 11`，与 TF 的半透明无碰撞、发光传送门一致；
- **产物里的落位必须严格是这个形状**（LeviLamina 源码 `Mod.cpp` 里写死的）：

  ```
  mods/twilightforest/
  ├── manifest.json                      # name 必须是 twilightforest
  ├── twilightforest.dll
  ├── behavior_packs/twilightforest/manifest.json
  ├── resource_packs/twilightforest/manifest.json
  └── lang/
  ```

  即 `getBehaviorDir() = <modDir>/behavior_packs`、`getResourceDir() = <modDir>/resource_packs`，
  且这两个目录下**每个子文件夹各是一个包**（子文件夹里才是 `manifest.json`）。
  `pack.ps1` 已按这个结构拷贝；`modDir` 由 `manifest.json` 的 `name` 决定，
  所以压缩包内顶层目录名与 `name` 必须一致（都是 `twilightforest`）。

---


## 64 已知差异

| 差异 | 原因 / 处理 |
|---|---|
| 不校验钻石掉落物的**投掷者** | 基岩版 `ItemActor` 不暴露 thrower；改为"附近 32 格内的钻石掉落物即可"。单人世界行为一致。 |
| 传送门无"单向门"状态（`is_one_way`） | Bedrock 自定义方块可以另开一个方块实现，本次未做（`shouldReturnPortalBeUsable = true` 时不需要）。 |
| 悬浮粒子用火焰粒子代替 `ParticleTypes.PORTAL` | 避免使用不确定的基岩版粒子名；雷声用 `LevelSoundEvent::Thunder`。 |
| 落点搜索简化 | 保留"±16 格找已有门 → 没有就搭门"的骨架，省略 `isIdealForPortal` 三档权重与 `TeleporterCache` 持久化缓存。 |
| 次元里没有暮色森林的生物群系/地形/结构 | 目标就是一个超平坦的空世界，只有 4 层地层 + 传送门。 |

---

---

## 5. 暮色次元：地形、群系、树木

### 5.1 地层（修复"进去什么都没有"）

四层结构不变：`-64` 基岩 / `-63` `-62` 石头 / `-61` 地表方块（草、水或雪）。

生成时机改成两层保险：

1. 传送前先 `worldgen::ensureChunk()` 铺落点区块；
2. 传送后玩家每 tick 都会 `worldgen::ensureAround()` 补周围区块（**这时区块一定已加载**，setBlock 不会静默失败）；
3. 每个区块生成完都会**回读基岩**确认写入成功，失败就不标记完成、下个 tick 重试；
4. 万一还是没写进去，聊天栏提示"地形没有生成成功，请把 LeviLamina 日志发我"；
5. 玩家掉到 `-64` 以下会被自动拉回地面。

### 5.2 三种群系

基岩版自定义维度只支持**单一生物群系**，所以"群系"是用两段值噪声（140 格 + 52 格）在地形/植被上模拟出来的：

| 群系 | 噪声区间 | 地表 | 植被 |
|---|---|---|---|
| 沼泽 | n < 0.38 | 草方块 + 浅水洼（噪声挖坑，坑底泥土） | 橡木、水边甘蔗、睡莲 |
| 平原 | 0.38 ~ 0.64 | 草方块 | 短草、蒲公英/虞美人/矢车菊/蓝花美耳草/雏菊；**暮色橡木 60% / 苍穹木 40%** |
| 雪原 | n > 0.64 | 草方块 + 一层雪 | 云杉 |

噪声是确定性的（按坐标哈希），同一位置永远属于同一群系。

### 5.3 移植过来的树

| 树 | 形状（按 TF 结构简化） | 方块 |
|---|---|---|
| 暮色橡木 | 1×1 树干，5~8 高；顶部两层 5×5+3×3 削角树冠；0~2 根侧枝带叶 | `twilightforest:twilight_oak_log` / `_leaves` |
| 苍穹木 | 2×2 树干，9~13 高；顶部 3~4 半径的**宽扁树冠**；底部 4 根板根 | `twilightforest:canopy_log` / `_leaves` |
| 橡木（沼泽） | 4~6 高的小橡木 | 原版 `oak_log` / `oak_leaves` |
| 云杉（雪原） | 7~10 高，锥形树冠 | 原版 `spruce_log` / `spruce_leaves` |

四种新方块：

- 原木：TF 的 `twilight_oak_log(_top).png`、`canopy_log(_top).png` 原样移植，`material_instances` 的 `up/down` 单独贴树皮顶面；
- 树叶：TF 的树叶在 Java 版用的是**原版 oak_leaves / spruce_leaves**（灰度图 + 生物群系染色）。
  基岩版对应贴图是 `.tga`，已转成 PNG 并按原版色调相乘染色：暮色橡木 `#598A2E`、苍穹木 `#619961`；
- 四种方块都有物品形态（创造栏「自然」），砍下来能拿到手，可以直接用来搭。

### 5.4 坐标

主世界 ↔ 暮色次元 **X/Z 1:1**，不做任何缩放。
