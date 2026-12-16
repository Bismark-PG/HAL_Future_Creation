# MVP-B 比赛音效接口清单

**2026-12-16 · 球的拾取、发射与碰撞音效**　比赛音库共 112 种用途，含 43 项车辆技能声音。大小车各有一份驾驶音效 DA，十份专属技能 DA 和五份特殊球 DA 可调各自的声音。表内“已有”标记沿用的四个字段。终场哨由结算演出单独管理。 [共用音效 DA](../../Content/Data/Audio/DA_MatchAudio.uasset) · [比赛音源](../../SourceArt/Audio/Match) · [驾驶音源](../../SourceArt/Audio/Driving)

## 比赛配乐与替换

四个阶段共用 [DA_BGM](../../Content/Data/Audio/DA_BGM.uasset)，在内容浏览器打开 `/Game/Data/Audio/DA_BGM`。原始文件见 [Music](../../SourceArt/Audio/Music)。音乐独立于下表的比赛音效，终场哨、欢呼、烟花和技能音仍走原有接口。

| DA 栏位 | 本版曲目 | 播放方式 |
|---|---|---|
| Title and Selection | V1 · BGM_Title | 标题、选车和练习房共用 64 秒循环，开赛倒计时淡出 |
| Match | V2 · BGM_Match | 开赛后循环 128 秒，转观战保持进度 |
| Fever | V2 · BGM_Fever | 接续普通比赛的相同小节，循环 128 秒 |
| Fever In | V2 · BGM_Fever_In | 2 秒切入音，仅进 Fever 时播放一次，可留空 |
| Awards | V1 · BGM_Awards | 冠军亮相时播放一次，4 秒，可留空 |
| Results | V1 · BGM_Results | 颁奖短句之后循环 32 秒，离开结算时停止 |

**换歌**　把新的立体声 WAV 导入 `/Game/Assets/Audio/Music`，建议 48 kHz。打开 Sound Wave，把四条循环曲的 `Looping` 打开，另两条短音关闭。在 DA 展开对应栏位，把新音源拖到 `Sound`，保存后重新开始游戏。只换音频内容且沿用资产名时，也可以直接对原 Sound Wave 重新导入。随项目更新对应源文件。

**对拍**　替换同曲变奏时，建议保留 Fever 的 Sound Wave 设置 `Looping` 和 `Virtualization Mode → Play When Silent`。比赛和变奏会同步起播，变奏先静音，切入时直接接上同一个小节。比赛中会为此多占一条立体声音轨。如果没有开启静音播放，切换时会临时定位音频，可能听到短暂延迟。

**音量**　`Master Volume` 控制整套配乐，设为 0 可静音。每条的 `Volume` 乘在总音量上。试听混音里的人群和比赛音效无需混进正式音乐母带。

**换节奏**　比赛和 Fever 采用 4/4 拍，`Tempo (BPM)` 默认 120，首拍放在文件开头。Fever 触发后选下一小节首拍切入，已经踩在首拍时直接切入。场灯、护网和 HUD 共用该重拍。勾选 `Match Fever Position` 时，两条曲目应等长、整小节、段落对齐。若 Fever 换成独立曲目，取消勾选即可在切换点从头播。没有 Fever 曲目时继续播放普通比赛曲。

`Fever Lead Seconds` 表示切入音开头到重音的秒数，原版为 0.5 秒。没有前奏的短音填 0。触发距离首拍过近时跳过已错过的前奏，保留落拍。颁奖短句的时长从音源读取，留空则冠军亮相时直接进入结算循环。

## 范围和读法

| 配置范围 | 首轮 | 剩余选配 | 正式已配 |
|---|---:|---:|---:|
| 车辆通用驾驶与反馈 | 8 | 3 | 16 |
| 车辆技能 | 28 | 4 | 43 |
| 球的通用交互与五种特殊球 | 20 | 8 | 20 |
| 场地机关与道具 | 20 | 7 | 28 |
| 观众与赛事演出 | 5 | 3 | 5 |
| **合计** | **81** | **25** | **112** |

按可独立调节的声音用途统计，108 项通过 `Audio` 映射取声，另 4 项沿用原字段。特殊球和道具的投放预警共用事件名，音色在各自 DA 独立配置，计为两项。相同用途在两套驾驶音色中只计一次。车辆技能在首轮 28 项之外实装了原选配的冲撞推进、龙卷风消散，并新增 13 项起落、命中和动作反馈。

表中未特别注明的音效都在动作发生处 **3D 播放**，附近玩家按距离听到。“本人”指指定玩家的本地提示。“全场”指每台参与比赛或观战的客户端各播一次。`Loop` 指持续声音，表内写明挂在哪里、随什么变化、何时收起。

## 1. 车辆通用驾驶与反馈

| 动作 | 已配置接口 | 选配接口 | 玩家在什么时候听到 |
|---|---|---|---|
| 点火与引擎 | `Ignition`、`EngineIdleLoop`、`EngineLoop`、`EngineHighLoop` | — | 首次进入可驾驶状态时点火一次。低、中、高转根据油门、侧滑和相对本车极速的车速交叉淡化。 |
| 换挡、松油与倒车 | `GearShift`、`ThrottleLift`、`ReverseLoop` | — | 地面加速越过本车极速的 52% 和 81% 时升挡，分别降到 44% 和 73% 以下才退挡。高转松油时泄压，倒车有独立传动声。档位只影响声音。 |
| 滚动、急刹、手刹与抓地恢复 | `TireRollLoop`、`SkidLoop`、`BrakeRelease` | — | 接地时路噪随速度上升。起步、急刹、手刹与侧滑带出轮胎摩擦，腾空淡出。行驶中踩刹车后，刹停或松开时响一次。 |
| 车撞车、撞墙与落地 | `BodyImpact`、`Landing` | — | Host 结合冲量与相对擦过速度确认接触，在接触点播出金属刮擦。两车相撞共用一次触发，取接触点速度较快的一方音色。落地按离地期间最大下落速度触发一次轮胎压地、悬挂和底盘摩擦。 |
| 实际受伤、淘汰与眩晕 | `DamageTaken`、`Eliminated` | `Stunned` | 扣血由受击者本人听短反馈，淘汰在车位播一次。仅有物理推动时使用撞击声。眩晕如启用，取首次进入状态，同次逮捕或电击优先其专属反馈。 |
| 翻身 QTE 与技能可用 | `RecoveryTap`、`RecoveryFlip` | `RecoveryReady`、`AbilityReady` | 翻身 QTE 当前默认 6 下，只有操作者每次有效点按才听一拍，随进度变化。服务器真正开始翻身时在车上播动作声。可选提示分别对应出现复位机会、当前车型技能的可用能量或次数跨过门槛。 |

**按尺寸调音。** 小车 01、05、06、07、11、12 使用 [DA_Driving_Light](../../Content/Data/Audio/DA_Driving_Light.uasset)，大车 02、03、04、08、09、10 使用 [DA_Driving_Heavy](../../Content/Data/Audio/DA_Driving_Heavy.uasset)。每组 6 条循环和 6 条短音。调某组的音量、衰减、淡入淡出或冷却，直接编辑对应 DA 的 `Audio`。

**按车型覆盖。** [DA_Car_XX_Presentation](../../Content/Data/Car_Presentation) 的 `Driving Audio` 选择共享组。`Audio` 中同名条目优先，音源留空可单独静音，删除该条目后重新继承。未设置驾驶组的旧车仍可用公共库的单层引擎。受伤、淘汰、翻身和技能保持原配置。 [运行时混音](../../Source/HAL_Future_Creation/HALVehicleDrivingAudio.cpp) · [导入脚本](../../Tools/MatchAudio/ConfigureDrivingAudio.py)

## 2. 车辆技能

正式选车目录现有 Car03 至 Car12 共 10 辆车。下表同时保留测试车配置，Car01 与 Car11 共用滑油，Car02 使用通用加速。核对路径为选车目录 → 车型 Pawn → 车型 Definition 的技能授予 → 必要时读取比赛 PlayerState 的默认技能。 [选车目录](../../Content/Data/Gameflow/DA_VehicleCatalog_Default.uasset) · [车型回能配置](../Combat/Vehicle_Ultimate_Energy_CN.md) · [当前默认技能](../../Content/Blueprints/PlayerState/BP_HALPlayerState.uasset)

| 对应车辆与技能 | 正式接口 | 选配接口 | 发动、实际生效与结束 |
|---|---|---|---|
| Car01／Car11 · 铺滑油 | `OilOpen`、`OilLayLoop`、`OilClose` | — | 打开阀门，铺设时维持泵声。中途离地只停泵，恢复铺设不重复开阀。正常到时或铺满时关阀。对手踩油沿用场地滑油与轮胎声。 |
| Car02 · 通用加速 | `BoostStart` | `BoostLoop` | 加速实际生效时响一次涡轮升转，冷却或能量不足时无声。 |
| Car03 · 战斗陀螺 | `TopStart`、`TopSpinLoop`、`TopContact`、`TopStop` | — | 施放成功后弹出棘轮并持续切风，擦车和擦墙时触发金属接触声。退出自转时降转、落锁。持球发射校验失败时全程静音。 |
| Car04 · 蛮牛冲撞 | `ChargeStart`、`ChargeDriveLoop`、`RamHit`、`ChargeStop` | — | 冲锋开始时增压，持续声跟随车身，退出时卸压。只有服务器确认正面冲撞命中才播重音。关闭冲撞粒子仍有命中声，施放失败时不播卸压声。 |
| Car05 · 龙卷风 | `TornadoGather`、`TornadoLoop`、`TornadoLift`、`TornadoEnd` | — | 起点聚风，风柱成形后跟风眼移动。服务器施加向上冲击时在受力处播卷飞声，目标免疫或未被卷起时不播。进入消散阶段时收风一次。 |
| Car06 · 警车追缉 | `FX.SirenSound`（已有）、`PursuitWarning`、`ArrestClasp` | — | 警笛跟施放车直到追缉结束。通缉接近阈值时仅被追者听预警，离开后随进度回落。判定逮捕成功才在目标处播锁扣声。施放车短暂失控期间按实际追缉状态续播。 |
| Car07 · 极限变道 | `ShiftJet` | `ShiftSettle` | 带方向的侧移获准时喷射一次。素材内含短促的轮胎擦响和悬挂回落，后续滑行沿用普通轮胎声。 |
| Car08 · 烟幕 | `SmokeOpen`、`SmokeVentLoop`、`SmokeObscured`、`SmokeClose` | — | 开罐、排气和关阀分开。作用于本地受遮挡玩家的短音独立播放，保留其他比赛声音。 |
| Car09 · 高压水炮 | `Siren`（已有）、`WaterOpen`、`WaterJetLoop`、`WaterContactLoop`、`WaterHitFirst`、`WaterHitNext`、`WaterHitLast`、`WaterWall`、`WaterClose` | — | 警号跟车，水柱跟喷口，溅水跟主要接触点。首次撞墙、推车成功和停喷卸压单独触发。见[水炮配置](../Combat/Car09_Water_Cannon_CN.md)。 |
| Car10 · 钩锁甩投 | `HookCast`、`HookLatch`、`HookSwing`、`HookThrow`、`HookReel` | `HookSwingLoop` | 出钩、扣住、开始甩动、实际抛出、收链分开。方向确定并进入甩动时响一段短促拉紧声，落空不会响命中和甩动声。 |
| Car12 · 震荡钉镖 | `DartThrow`、`DartPin`、`PinSignal`（已有）、`PinnedWarning`、`DartBurst` | `DartFlightLoop` | 出手在车头。确认挂镖时，附近听到金属扎入，施放者单独听命中确认，被钉者单独听一声可辨认的危险提示。按每枚镖的首次挂载去重。手动和到时引爆共用目标车上一声，落空或清理随飞行收尾。 |

**配置建议**　专属技能随各自现有 `DA_Ability_*` 配置。钩锁用 `DA_Ability_HookThrow`，铺油用 `DA_Ability_SlipperyTrail`。通用加速读取 `DA_MatchAudio.Audio` 中的 `BoostStart`。技能栏图标、车型选择、声音播放三者按各自的来源核对。 [技能 DA 目录](../../Content/Data/Abilities) · [钩锁各阶段](../Combat/Hook_Throw_Ability_CN_v0.1.md) · [Car12 挂镖与引爆](../Combat/Car12_Batarang_CN.md)

**联机播放。** 陀螺和冲撞跟随本次技能的起止状态发声。更新特效或短暂眩晕不会重播起音。滑油和烟幕分别在首个油迹和首团烟雾的位置开阀。收到这些状态时，距离开始已超过 0.85 秒就跳过起音，仍按当前状态播放持续声。实际命中由主机确认，单次接触声沿用非可靠事件，弱网下仍可能漏听。

## 3. 球的交互与五种特殊球

当前特殊球盘有爆炸球、黑洞球、陨石球、定时炸弹球和跟踪导弹球。主球和特殊球共用持球与发射规则，球型可以覆盖音色。连续动作和结算要能听出区别，尤其是导弹寿命到期的熄火声、炸弹引信归零的爆响、场上自由球到期的消散声。

主球和五种特殊球共用四条基础音源。拾取（`BallCapture`）用上扬的吸入声和扣合声确认球权，发射（`BallLaunch`）用弹击和向外掠过的气流。命中车辆（`BallHit`）有较重的冲击和短金属尾音，碰撞场景（`BallBounce`）用约 0.18 秒的弹跳声。专属爆炸、挂车、预警和受击方本地提示仍各自独立。

| 球型或阶段 | 首轮接口 | 选配接口 | 玩家听到的动作 |
|---|---|---|---|
| 主球与适用球型 · 球权和碰撞 | `BallCapture`、`BallDrop`、`BallLaunch`、`BallBounce`、`BallHit` | `BallRollLoop`、`BallDisarmed` | 车头取得球、被撞脱球、成功发射分别在球位响。反弹按碰撞强度限频，有效打中车用命中音。可选解攻声只在攻击球被解除资格时响。通用命中与专属爆炸择一作为世界主声。 |
| 投放、自然退场与主球回场 | `BallArrival`、`BallExpire` | `BallLifeWarning`、`PrimaryBallReturn` | 盘心实际出现球时播到场音，五种球可覆盖。自由寿命到期或导弹飞行到期用各自消散音。可选临期声依据相应寿命。主球出界后回场可用独立短音，换图清场静默。 |
| 普通球过电 | `BallCharged` | `ChargedBallHit` | 符合条件的普通球真实带电才在球位起音。带电命中可为通用命中换音色。一次穿过电幕，电墙与球共用这次充电反馈。 |
| 爆炸球 · `DA_Ball_Explosive` | `ExplosiveBurst` | — | 有效直击、撞实体墙或通电幕时，在爆心播一次。滚地沿用球体接触声，范围击中几辆车都只响一次爆炸。 |
| 黑洞球 · `DA_Ball_BlackHole` | `BlackHoleSeedHit` | — | 有效撞车或挡墙时在命中处播塌缩短音。落地点生成的黑洞接手吸引与强拉声。球自然退场只播消散。 |
| 陨石球 · `DA_Ball_Meteor` | `MeteorMark`、`MeteorFall`、`MeteorImpact` | `MeteorTargetWarning` | 发射起升复用发射音。在预告落点起标记声，锁定落点转为下降尖啸，落地才播一次重击。有效对手可选本人预警，无目标的固定落点依然有世界预告。 |
| 定时炸弹球 · `DA_Ball_TimedBomb` | `BombMount`、`BombTransfer`、`FuseBeat`、`TimedBombBurst` | `BombPatrolLoop` | 初次上车是点火磁扣声，转交是旧扣松开到新扣合上的一组动作。原球被挤掉仍走普通脱球。引信跟球，随剩余时间加快，转交或掉地从当前剩余时间续拍。挂车归零只打持有者，声音在车头。落地归零对范围内所有车辆生效，爆声在地面，两者可换音色。未点火巡游到期走自然消散。 |
| 跟踪导弹球 · `DA_Ball_Homing` | `MissileMotorLoop`、`MissileOffscreenWarning`、`MissileImpact` | `MissileLockLost` | 点火起射覆盖通用发射音，推进声跟弹体，音高随实速上升。只有被锁定者在导弹出屏时听方位提示，回屏、永久失锁、命中或消失即收。射出时没有对手就直飞。高速甩开或传送导致失锁后继续推进，撞中才爆，烟幕不会解除追踪。选配脱锁音仅提示原目标。 |

**配置建议**　通用项提供默认音色，在同一份球型 DA 的 `Audio` 分组覆盖。补给盘负责投放前的预告，球负责真正出现。特殊球已有的到场、消散、命中和挂车命中表现可作为接线点。定时炸弹的磁扣声优先于同次普通拾球声。 [五种球型 DA](../../Content/Data/Balls) · [球型与生命周期](../Combat/Special_Ball_Base_CN.md) · [已有表现事件](../../Source/HAL_Future_Creation/HALSpecialBallCue.h)

## 4. 场地机关

当前[正式比赛图](../../Content/Maps/MVPB_Match.umap)有 4 个能量脉冲、2 根陷阱生成柱、4 个特殊球盘和一对传送门。道具从场外抛入，旧道具盘不参与投放。直接摆放和运行时生成的同类效果共用配置。弹簧拳仍保留独立音色。第二版包含下表 28 条音源和球类的 `BallArrival`，合计 29 条。 [场地效果生成柱](../Combat/Arena_Effect_Generator_CN_v0.1.md)

| 机关 | 已配置接口 | 选配接口 | 触发、位置与复用 |
|---|---|---|---|
| 能量脉冲 | `PulseCharge`、`PulseFire`、`PulseHit` | — | 圆环蓄力与发射跟随同一轮的阶段时间。近处蓄力时远端引擎和观众声短暂减弱。Host 确认打中车辆后，由对应脉冲机关单独多播接触点的命中音。 |
| 弹簧拳 | `PunchWindup`、`PunchExtend`、`PunchHit` | `PunchRetract` | 主机在进入前摇和出拳时起声，客户端按已同步的动作周期在本地播放这两声。实际打到车才在接触处追加重击。持续贴靠不连打。 |
| 电墙 | `ElectricWallLoop`、`ElectricDischarge` | — | 近处才听有效电幕的底噪。电击判定触发时在车身接触点放电。电场命中共用此声，可覆盖音色。球充电由球型负责。 |
| 电场球体 | `ElectricFieldOpen`、`ElectricFieldLoop` | `ElectricFieldClose` | 开始扩张时起电弧，持续阶段保留低电流，消散时淡出。实际触车才播一次放电。电场与电墙对车产生弹开、眩晕，受伤提示单独以真实扣血为准。 |
| 黑洞 | `VortexOpen`、`GravityLoop`、`GravityPulse` | `VortexClose` | 地面张开时起声，持续吸引使用固定在中心的低风压。强拉前从同一循环提起音调，实际强拉加一拍，消散收尾。场地黑洞和黑洞球产生的力场共用。 |
| 扩散油膜 | `OilSpread`、`SlickContact` | `OilRecede` | 扩散前沿从场心摊开，进油后只在真正受打滑影响的车轮处播一声，随后交给轮胎侧滑。与车辆铺油共享接触音，连续跨油段或重叠区只算一次进入。 |
| 扩散治疗区 | `HealFieldOpen`、`HealingReceived` | `HealFieldLoop` | 扩散时在场心起声，目标确实恢复 HP 时仅本人听回复。持续治疗合成短句或限频，满血经过仅听区域声。 |
| 场地效果生成柱 | `ForecastRoll`、`ForecastLock` | `ForecastCountdown` | 滚动音跟看板转速减速，结果定下才在柱上响锁定音。可选倒计时跟剩余预告时间。归零后由实际生成的油膜、黑洞或电场播出场声。 |
| 特殊球生成盘 | `SupplyIncoming` | — | 各盘预警使用供球 DA 的 `SW_SupplyIncoming`。成功投放时由球型 DA 播放 `BallArrival`。 |
| 道具飞入 | `SupplyIncoming` | — | 飞入时在预定落点播放一次道具 DA 的 `SW_PickupWarning`，落地后才可拾取。 |
| 道具拾取 | `PickupHeal`、`PickupEnergy`、`PickupGuard`、`PickupBoost` | — | 依次对应回血、回能、冲击免疫、加速。确认领取后各端在道具位置播放一次。仅缺少对应条目时回退到蓝图 `PickupSound`，条目留空可静音。 |
| 双向传送门 | `PortalEnter`、`PortalExit`、`PortalBlocked` | `MembraneTouch` | 同一次成功传送在两门各播一端，黄、蓝方向复用。堵门只在尝试的入口短促反馈。选配贴膜声在开始接触时轻响，贴住期间不会循环触发。携球车辆算一次，独立球、龙卷风和飞镖各按实际穿越一次。 |

**配置建议**　机关共用音色在 `DA_MatchAudio.Audio` 中按事件调整，同类实例复用。投放预警分别调[供球配置](../../Content/Data/Balls/DA_Arena_SpecialBallSupply.uasset)和[道具配置](../../Content/Data/Pickups/DA_Arena_PickupSupply.uasset)的 `Audio`。道具飞入和拾取时都显式传入道具 DA，勿将其加入全局 `SkillProfiles`，以免覆盖特殊球预警。Fever 改变生成器的等待时间后，预警跟随新一轮的实际进度。 [传送门](../Combat/Arena_Portal_CN.md) · [治疗区](../Combat/Expanding_Healing_Area_CN_v0.1.md)

## 5. 观众、Fever 与烟花

| 场地演出 | 首轮接口 | 选配接口 | 时机和听众 |
|---|---|---|---|
| 平时的观众与比赛反应 | `CrowdLoop`、`CrowdReaction` | `MatchIntro`、`MatchOutro` | 比赛期间每个本地视角一层低音量人群底声。重击或淘汰等已结算的精彩事件可引一阵欢呼，多件同时发生时取最强一次并留冷却。可选开赛与结算短句随比赛阶段播放。开场烟花共用下方已列入首轮的喷发、火星两项。 |
| 进入 Fever 与持续气氛 | `CrowdCheer`（已有） | `FeverCrowdLoop` | 进入横幅窗口时，车手和观战者各听一次全场欢呼。随后可把同一观众底声推热，如需不同人群录音再加独立循环并交叉淡化。回合结束收尾。 |
| 开场与 Fever 看台烟花 | `FireworkLaunch`、`FireworkCrackle` | — | 同一组接口供两次庆典使用。每束窄火花开始时在看台点位播短促的喷发声，细碎噼啪随火星上行和散落收尾。两段分别调音量和距离，同一批邻近喷束合并听感。 |
| 淘汰与 Fever 场内喷花 | `FireworkLaunch`、`FireworkCrackle` | — | 每批淘汰触发一轮四口齐喷。同批进入 Fever 时采用 Fever 演出。Fever 的四个场内喷口同时启动，与两组看台错拍。 |

**配置建议**　点位属于正式比赛图，开场和 Fever 共用位置与两段音色，分别配演出节奏。已有 `DA_MatchFever.CrowdCheer` 继续负责 Fever 人群欢呼。场内原有八组看台特效会独立随机播放小烟花，火星朝向看台。新演出由比赛开场和 Fever 事件驱动，用面向场内的窄束，各端按同一回合时刻同步画面和声音。 [看台现有特效与落点](ArenaFloor_SatinMetal_CN.md#arena-full-cheers) · [比赛开场](../../Source/HAL_Future_Creation/HALPracticeRoomTravel.cpp) · [Fever 入场](../../Source/HAL_Future_Creation/HALRoomComponent.cpp)

## 沿用原播放入口的四个字段

| 配置资产与字段 | 当前素材 | 当前播放方式 |
|---|---|---|
| `DA_Ability_Car06_PolicePursuit → FX.SirenSound` | `SW_PursuitSiren` | 追缉车上的 3D 警笛循环，已有音量、内半径和衰减距离。 [播放入口](../../Source/HAL_Future_Creation/HALPolicePursuitPresentation.cpp) |
| `DA_Ability_Car09_WaterCannon → Siren` | `SW_FireSiren` | 消防车上的 3D 高低双音警号，已有音量和距离配置。 [播放入口](../../Source/HAL_Future_Creation/HALWaterCannonPresentation.cpp) |
| `DA_Ability_Car12_Batarang → PinSignal` | `SW_PinSignal` | 挂镖成功后仅施放者听一次 2D 确认音。它和目标车上的金属扎入声有不同听众。 [播放入口](../../Source/HAL_Future_Creation/HALBatarangPresentation.cpp) |
| `DA_MatchFever → CrowdCheer` | `SW_FeverCheer` | 本地 2D 入场欢呼，依据回合与横幅有效窗口去重，错过横幅窗口的玩家跳过这次欢呼。 [播放入口](../../Source/HAL_Future_Creation/HALRoomComponent.cpp) |

## 技能、机关与球音源维护

- 所有技能源文件为 48 kHz、16 位单声道 PCM。9 条循环使用独立音源，起音、接触和结束根据技能阶段触发。技能表在 [SkillSounds.py](../../Tools/MatchAudio/SkillSounds.py)，源文件和初始音量在 [Bank.json](../../SourceArt/Audio/Match/Bank.json) 同目录。日常微调直接编辑对应 DA。
- [GenerateSounds.py](../../Tools/MatchAudio/GenerateSounds.py) 会保留技能、机关和上述四条球音效母带。通过 Unreal Editor Python 运行 [ConfigureMatchAudio.py](../../Tools/MatchAudio/ConfigureMatchAudio.py) 时，以下三个参数只能选一个。全部省略时执行整套比赛音库和场地配置。
- `-BallsOnly` 只更新 [BallSounds.py](../../Tools/MatchAudio/BallSounds.py) 列出的四个 Sound Wave，保持共用 DA 和球型 DA 的设置。源文件为 48 kHz、16 位单声道 PCM，均为单次播放。
- `-ArenaOnly` 仅导入 [ArenaSounds.py](../../Tools/MatchAudio/ArenaSounds.py) 列出的 29 条单声道音源，保留现有条目的音量、距离、淡入淡出和限频。其中电墙、电场、黑洞和生成柱滚动为循环。
- `-SkillsOnly` 会用音库初始值恢复整组技能的声音、音量、淡入淡出和限频。

## 配置与联机播放

- **每个接口至少可配声音和音量。** 声音引用使用 `USoundBase`，可填 Sound Wave、Sound Cue 等可播放资源，留空即可静音。世界声支持距离衰减，循环支持淡入淡出。`RetriggerSeconds` 调同源短音的最小间隔，`FadeSeconds` 调循环淡入淡出。距离用厘米，时间用秒。驾驶与技能状态驱动音高。已有四个字段沿用各自的播放参数。
- **位置与听众。** 发射、碰撞、爆炸和穿门按世界位置播放，附近车手与观战镜头按距离听见。导弹屏外预警只给被锁定者，挂镖确认只给施放者。私人提示在换车、切观战或目标失效时停止。优先保留本人面对的导弹、炸弹引信、弹簧拳前摇，让看台和远处发动机在这些声音出现时稍退。
- **触发与去重。** 权威状态确认命中、扣血、传送、转交和爆炸。确认的世界短音走单次多播，本地按来源、用途和冷却限频。复用阶段复制的声音按服务端起始时刻去重。受伤、治疗、回正点按和追缉预警由目标控制器接收，被挂镖者和屏外导弹则由本地所有权与威胁状态判定。以爆炸球打中两辆车为例，世界里是一声爆炸，两个确实扣血的玩家各自可听一声受击，观众最多欢呼一次。
- **持续声跟实体，重复接触要限频。** 车、球和独立技能各自拥有循环。穿门后移动声源，状态结束或 Actor 销毁时收音。晚加入或重新进入相关范围时，按当前阶段和服务器时间续播引信、风柱、警笛等循环，跳过已经过去的一次性声音。Dedicated Server 只产生事实，播放在有听众的客户端进行。
- **后续验收用听众做交叉检查。** 在正式图分别从施放者、被命中者、附近第三辆车和观战位试听。重点核对主机有没有双响、导弹出入屏是否及时收音、转交后引信是否连续、堵门时对门是否安静，以及 Fever 欢呼中能否听清来袭提示。

## 兼容与测试内容

正式清单以可选车型、供球池、正式图及其生成内容为范围。工程里还留有以下可单独启用的入口，供测试图需要时复用。

| 工程内容 | 如启用时如何配 |
|---|---|
| `GA_ImpactImmunity` 独立抗冲击技能 | 目前正式车型均未直接授予。可扩展“抗冲击开启”“确实抵抗了冲击”两声，结束接尾音。受击伤害仍按战斗结算判断。 [技能定义](../../Source/HAL_Future_Creation/HALImpactImmunityAbility.h) |
| 固定移动区域 | 工程有固定减速、打滑 BP，移动区域类型还支持阻力。固定打滑复用滑油接触及轮胎声。减速和阻力可共用一组进入／离开过渡，按车辆实际生效状态切换。 [区域类型](../../Source/HAL_Future_Creation/HALMovementAreaTypes.h) |
| 测试炸弹 `AHALBombActor` | 调试生成的独立炸弹可复用引信与爆点音色，按它自己的引爆时刻播放。定时炸弹球的磁扣、易手仍为球型专有。 [独立炸弹](../../Source/HAL_Future_Creation/HALBombActor.h) |

## 已定取舍和首轮制作标准

1. **驾驶与赛事底声。** 大小车分组使用动力与轮胎音色，远端车的连续驾驶声降低到本车的 55% 后再按距离衰减。重击和淘汰触发有冷却的观众反应。Fever 入场欢呼一次，后续提高人群底声的活跃度。
2. **被钉者私人警告列入首轮。** 被挂镖瞬间响一次，和施放者的成功提示采用容易区分的节奏。能随时手动引爆，因此传达的是“你身上有镖”。
3. **首版声音采用未来感、Party Game 的体育赛场风格。** 首轮先对齐动力拉转、Car06 警笛和看台烟花的音色。警笛保留可辨认的高低呼应，重做音头、扫频和循环衔接，再和原版以相近响度对比。四人混音时从被挂镖者、被导弹锁定者视角试听，检验发动机、警号和欢呼叠加时私人提示的清晰度。

**看台烟花点位。** `MVPB_Match` 的 `Presentation/Match Fireworks` 内有四个 `StageSpark_*`，可单独移动、转向。局部 +X 朝场内，`Elevation` 控制仰角，`SparkSpeed` 控制喷速，`JetSeconds` 控制持续时间。窄直金白火花从座区边缘斜向场内上方，顶端散成细星。开场取比赛从 `Countdown` 进入 `Playing` 的一拍，短促齐发。Fever 随入场欢呼以两对点位错拍喷发，两种节奏各播一组。用中场与靠边的默认跟车镜头实拍，调整出镜长度、亮度与覆盖位置，让球轨迹和场地预警清楚可读。礼花的游戏表现不参与碰撞和伤害。

**场内烟花点位。** 同一文件夹的 `Infield` 下有四个 `InfieldSpark_*`。喷口嵌在钢板上，中央喷出金白色长丝，外侧散出琥珀色火星。车辆被淘汰时，四口按主机给出的同一时刻齐喷。同时淘汰多辆车也只触发一轮。四口的 `Pair` 均为 `0`，在 Fever 开始后第 0.20 秒齐喷，正好落在两组看台烟花之间。Fever 按各自的 `Jet Seconds` 持续喷发，淘汰取该值的 70%。按当前正式图的 0.20 秒设定，淘汰喷发持续 0.14 秒，余火随后自然散落。`Infield Streak Count` 调节每轮火星总数，`Spark Speed` 调节射程，`Elevation` 调节仰角。

**在正式赛场预览。** Development 游戏或 PIE 里打开 `~` 控制台。命令仅在输入窗口播放画面和音效，适合在当前比赛状态反复预览。

| 命令 | 画面 |
|---|---|
| `hal.Fireworks` | 在当前镜头内临时放一个喷口，预览一次淘汰喷花，播完自动收起。 |
| `hal.Fireworks ko` | 四个固定场内喷口同时播放一轮淘汰烟花。 |
| `hal.Fireworks fever` | 依次播放首组看台、四个场内喷口齐喷、次组看台。 |

**素材维护。** 日常改音色可在对应 DA 替换 `Sound`，改响度调 `Volume`，换源文件可用编辑器的 Reimport。批量重建请参阅上文「技能、机关与球音源维护」。`VerifyMatchAudio.py` 可在独立编辑器的 Python 命令行只读复核比赛音库、五种特殊球的音效映射及正式选车目录中的实际主技能。默认输出 `Saved/MatchAudio/BankReadback.json`。

**2026-12-13 素材复查。** 96 条比赛音源与绑定通过校验，17 条循环通过接缝检查。43 条技能素材中有 9 条循环。正式比赛和练习房的 Windows Cook 已核对全部 43 条技能音源、十份专属技能配置与通用加速。下节为首版音库的历史记录。

## 2026-12-01 运行复查

| 场景 | 方法与实测结果 |
|---|---|
| 连续施放烟幕和滑油 | 用正式技能配置在同一辆车上各起两次效果。声音各随本次施放的实体管理、声源跟随车身。销毁较早的实体后，后一次的声音继续播放，销毁后一次实体时才收音。 |
| 私人提示 | 飞镖用 60 ms 主机出站延迟，客户端钉中主机，双方各收到一次掷出、扎入和爆炸，只有被钉的主机收到私人警告。导弹用 80 ms 主机出站延迟，锁定客户端，屏外提示只到达该客户端。世界命中声在两端各响一次。 |
| 四人换图连赛 | 四个本地进程走正式 Exhibition 流程，打完两局并返房。公共球声直接使用本地配置，有独立声音的球型通过稳定资产路径传递覆盖项。修复后四端各通过 1 次，无测试警告，两局主球触地和开场四束烟花在每端均有记录。首局测试会提前返房，第二局完整播到火星尾声。 |
| 开场与 Fever | 正式比赛图用 D3D12 和实际音频设备运行。开场四点齐发，Fever 第二对延后 0.42 秒，重复通知只播一轮。比赛结束后观众循环停止。约 7.6 秒的 48 kHz 立体声主混音录音有信号，未出现满幅削波。中场与近看台各拍一帧，靠边的跟车视角能看到斜入场内的窄束火花。 |
| 构建与入包 | UE 5.8.3 Win64 Development 的 Editor 和 Game 均编译成功。66 项相关自动化通过，正式图声画回归 1/1。Windows Cook 成功，成品资产注册表含全部 81 份声音、音效库和喷束材质。Cook 保留了此前同图已有的一条 `WAITING` 文本本地化警告。 |

本机报告在 `Saved/MatchAudio`，其中 `BankReadback.json` 可查每份原音与导出的对照，`StagePlayback/StageMix.wav` 可试听实机输出。控制台运行 `Automation RunTests HAL.RenderSmoke.MatchAudio.StageAndAudience` 可复测声画、循环清理并重新录音。测试使用正式比赛图、Listen GameMode 和音频设备。在后台离屏录制时，测试进程设置 `au.DisableAppVolume 1` 以免失去窗口焦点后系统静音。四人同时开技能时，警告与人群的相对响度仍留给团队真人试听。

Editor 复建使用 `BuildAndLaunch.cmd -NoLaunch -NoPopup`。为确认非编辑器模块也能链接，另行调用同一引擎的 `Engine/Build/BatchFiles/Build.bat HAL_Future_Creation Win64 Development -Project=D:/HAL_Future_Creation/HAL_Future_Creation.uproject -WaitMutex -NoHotReload -NoLiveCoding -Log=D:/HAL_Future_Creation/Saved/MatchAudio/GameBuildFinal.log`。
