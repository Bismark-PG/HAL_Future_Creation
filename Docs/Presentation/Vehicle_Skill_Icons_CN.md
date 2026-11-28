# 车辆技能图标 · 方案 B

这套 512 × 512 透明纹理供主界面和选车页共用。每张用一种车型色作为切角底牌，暖白剪影表示技能动作。Car03 和 Car04 沿用定稿里的陀螺和蛮牛。其他车辆的底色参考实际车型的俯视涂装，浅色车的底牌适当压暗，给白色剪影留出对比。[整套预览](Images/VehicleSkillIcons_B.png)

## 车型对应

在 Unreal 的 `/Game/UI/UI_Textures/SkillIcons` 可以按下表的文件名查找 Texture2D。[透明 PNG 源图](../../SourceArt/SkillIcons/Competition) · [制图提示词](../../SourceArt/SkillIcons/Competition/Prompts.json)

| 车型 | UI 展示 | 纹理 | 底牌 |
|---|---|---|---|
| Car01 | 车号 01 占位 | `T_Skill_Car01_Placeholder` | `#C53D8F` |
| Car02 | 车号 02 占位 | `T_Skill_Car02_Placeholder` | `#19795B` |
| Car03 | 战斗陀螺 | `T_Skill_BattleTop` | `#F2B411` |
| Car04 | 蛮牛冲撞 | `T_Skill_BullCharge` | `#14ADA9` |
| Car05 | 龙卷风 | `T_Skill_Tornado` | `#1686AE` |
| Car06 | 警笛追捕 | `T_Skill_PolicePursuit` | `#465C6F` |
| Car07 | 侧向换线 | `T_Skill_SideShift` | `#DA581C` |
| Car08 | 烟幕 | `T_Skill_SmokeScreen` | `#355FA4` |
| Car09 | 消防水炮 | `T_Skill_WaterCannon` | `#C63849` |
| Car10 | 钩锁甩投 | `T_Skill_HookThrow` | `#727D84` |
| Car11 | 滑油 | `T_Skill_SlipperyTrail` | `#6C9437` |
| Car12 | 蝙蝠飞镖 | `T_Skill_Batarang` | `#32373C` |
| 共用 | 通用加速 | `T_Skill_MovementBoost` | `#3B6483` |
| 共用 | 冲击免疫 | `T_Skill_ImpactImmunity` | `#6D598C` |

**本次确认 Car10 展示钩锁、Car11 展示滑油。** 两辆车当前的车型 DA 都沿用 PlayerState 默认加速。Car01 测试装配为滑油，Car02 测试装配为通用加速，两辆车的技能 UI 均采用车号占位。正式选车目录现已收录 Car01 至 Car12。[车辆目录和旋转预览配置](../Networking/RoomView_Vehicle_Skill_Card_CN.md#维护选车目录和旋转预览)

## UI 使用

UMG 的 `Image → Brush → Image` 可以直接指定对应纹理。用白色 Tint、方形尺寸框，并保留纹理内的透明边距，让蛮牛的角尖完整露出。车辆列表或 HUD 推荐从 48 × 48 试起，技能详情页可使用更大的相同纹理。

现有 Catalog 的 `Icon` 是车辆缩略图，也是静态预览图的回退来源。技能图标使用独立的可选 `SkillIcon`，配置入口为 `/Game/Data/Gameflow/DA_VehicleCatalog_Default → Vehicles → 对应车型 → Skill Icon`（可在 Details 搜索 `Skill Icon`）。该字段仅用于展示，不决定车辆实际授予的技能。[选车 UI 引脚与技能卡接法](../Networking/RoomView_Vehicle_Skill_Card_CN.md)

<a id="skill-icon-catalog-20261129"></a>

## 2026-11-29：可选 SkillIcon 字段与目录预填

`FHALVehicleCatalogEntry` 新增 `TSoftObjectPtr<UTexture2D> SkillIcon`，Editor 可编辑、蓝图只读，分类为 `Display|Skill`；默认留空，目录有效性检查不要求必须配置。已通过独立 Unreal Editor 的 Python 接口，按上表为正式目录 `Car_01` 至 `Car_12` 保存对应引用。Car01／02 保持车号占位；Car10 使用钩锁、Car11 使用滑油图标。

该次字段配置仅完成字段与目录预填，没有修改 MatchHUD、原生能量条开关、RoomView、比赛资源预载、车辆技能授予或纹理素材。下一步接入 UI 时，可从已有 `View.LoadedCatalog` 按 `View.SelectedVehicleId` 查到 `SkillIcon`；后续的比赛预载接入见下节。

验证：UE 5.8.3（CL 58210709）统一入口 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 增量编译成功（16 actions）；另一个独立 Editor 进程从磁盘读回，12/12 图标与本表一致，全部可载入为 Texture2D，未配置条目的默认值为 None，目录中除 SkillIcon 外的字段与写入前完整导出一致。现有 `HAL.FutureCreation.GameFlow.GF2.ConfiguredCatalogAssets` 回归 1/1 通过，测试事件零警告／失败。未执行 Game Target、Cook、PIE 或 HUD 画面验收。

本机证据：`Saved/SkillIconConfig/20261129/Configure.json`、`Verify.json`、`BeforeCatalog.json`、`CatalogTest/index.json`；构建记录为 `Saved/BuildTool/BuildAndLaunch_20261129_054829_106_381e93`。首次受限环境调用停在引擎锁等待，未进入编译；结束该次等待后，经授权用同一入口完成上述构建。编译保留既有 C4305 与 C4996 警告。

<a id="skill-icon-preload-20261129"></a>

## 2026-11-29：仅预载本局已选车型的 SkillIcon

`HALNetworkPresentation.cpp → UpdateMatchResources` 在既有 `MatchVehicleIds` 循环中增加一处 `AddMatchResourcePath(Entry->SkillIcon.ToSoftObjectPath())`。该列表来自本局房间成员选择的车型，每个本地 GameInstance 为本局参赛玩家的已选车型准备图标；沿用车型／资源路径去重，未选车型的图标不会从整个 Catalog 被遍历收集。可选空引用直接跳过。

图标复用现有异步加载、资源强引用、纹理常驻及就绪检查，持有至返房／离开时释放。没有新增预载管理器、轮询、RPC 或比赛阶段，也没有修改 Catalog、纹理、MatchHUD 或原生能量条开关。生产代码改动仅一行；现有 `MatchPreloadRosterScope` 夹具增加已选技能图标进入列表、未选技能图标排除、空引用不入队三项检查。

验证：UE 5.8.3（CL 58210709）统一入口 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 增量构建成功（7 actions，UBT 70.04 秒），保留既有 C4305 警告。独立 NullRHI Editor 的 `HAL.FutureCreation.GameFlow.UIIntegration` **13/13 通过**，测试事件零警告／失败／未运行，包含更新后的预载范围与已有加载等待、资源常驻／释放、取消及下一局回归。保护清单中 UI／Data／Config／uproject 和上一步目录头文件 **173/173 SHA-256 保持**。未执行本次 Game Target、Cook、PIE／双端旅行或 D3D 纹理画面复测。

本机证据：`Saved/SkillIconPreload/20261129/{Summary.json,UIIntegration/index.json,BeforeHashes.json,AfterHashes.json}`；构建记录为 `Saved/BuildTool/BuildAndLaunch_20261129_060239_704_615a6c`。下一入口为 MatchHUD 接入技能图标占位与关闭原生条。

<a id="skill-icon-display-diagnosis-20261129"></a>

## 2026-11-29：MatchHUD 图标不显示的只读诊断

用户随后保存的 `WBP_GF_MatchHUD` 已有 `SkillIconImage`（父 SizeBox 为 256×256）和 `RefreshSkillIcon(InView)` 函数，函数内部从 `InView.LoadedCatalog.Vehicles` 按 `InView.SelectedVehicleId` 找到 SkillIcon，并已连接 `SetBrushFromSoftTexture`。但 Event Graph 的执行链只有 `ReceiveMatchView → Set LoadedCatalog → RefreshPlayers`，末端未继续连接；导出的蓝图没有任何调用 `RefreshSkillIcon` 的节点。因此图标函数未接入刷新入口，Image 保持空 Brush。

最小修正：在现有 `RefreshPlayers` 后连接 `RefreshSkillIcon`，将 `ReceiveMatchView.View` 原始结构连接到其 `InView`，编译保存。保存后的 Class Defaults 中 `Show Native Ultimate Meter` 仍为 true，完成替换时需设为 false。另有无效图标分支在清空 Brush 后将 Visibility 设为 `HitTestInvisible`；若目标是完全隐藏占位，应改为 `Collapsed`。后两项与缺少函数调用分别处理。

最近实际运行日志显示 Car04 的 `T_Skill_BullCharge` 已载入／构建，随后 `Match preload ready`（Roots=25、Textures=72、RenderChecks=1）；独立 Editor 只读重载目录确认 Car04 仍映射到该纹理。此次未改源码或蓝图、未编译／保存资产，172/172 份 UI／Data／Config／uproject SHA-256 保持；没有执行修正后的动态或画面复测。

证据：`Saved/SkillIconDiagnosis/20261129/{MatchHUD.t3d,GraphSummary.txt,ReadOnlyReport.json,BeforeHashes.json,ReadOnly.log}`，均由官方 Editor 文本导出／Python 只读接口取得。蓝图已有用户未提交修改，原样保留。下一入口为补齐上述调用和输入接线，再在正式 Match 验收图标及显隐。

## 验证

在本机 UE 5.8.3 重开 Editor 进程，逐张核对 14 份 Texture2D 的尺寸、透明 PNG 重导入路径、sRGB 和 UI 纹理设置。采用 SimpleAverage 多级纹理和三线性过滤。Unreal Canvas 按表中顺序在深浅两种底色各画三行，对应 32、48、64 像素。Windows 定向 Cook 生成 14 个资源包，0 错误、0 警告。正式主界面和选车页的控件接线待 UI 集成。[引擎小尺寸实拍](Images/VehicleSkillIcons_B_HUD.png)
