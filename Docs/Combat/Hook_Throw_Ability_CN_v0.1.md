# 铁链钩取与侧向投掷技能 v0.1

## Car10 当前配置与选向提示

正式车型 Car10 使用 `DA_Ability_HookThrow`。服务器确认钩中后，出钩玩家的车身下方出现转向提示。键盘显示当前绑定的左右键，默认是 A、D。手柄显示带左右箭头的左摇杆。玩家可以在 1.2 秒的选向窗口内切换设备。服务器接受一个方向后，该侧短暂变成琥珀色。超时、受控中断或离开车辆时，提示消失。

| 本次出钩调校 | 调整前 | 当前值 |
|---|---:|---:|
| 从出钩口起算的射程 Range | 34 m | 40 m |
| 出钩／收钩速度 | 34／68 m/s | 50／68 m/s |
| 横向判定追加 Left Reach Extension／Right Reach Extension | 0／0 cm | 11／41 cm |
| 单侧瞄准修正上限 Aim Assist Half Angle | 0° | 10° |

| 此前已完成的钩头与甩动调校 | 初版 | 当前值 |
|---|---:|---:|
| 钩头显示倍率 Hook Scale | 2.12 | 2.90 |
| 命中半径 Hit Radius | 28 cm | 46 cm |
| 带链甩动时间 | 0.30 s | 0.32 s |
| 最大扫角／弧长 | 30°／2.5 m | 50°／4.5 m |
| 甩动最大加速度 | 200 m/s² | 280 m/s² |
| 末段水平速度上限 | 18 m/s | 30 m/s |

满射程出钩约 0.8 秒。钩头从中心向左可触及 57 cm，向右可触及 87 cm，高度和前后厚度按 46 cm 半径判断。出钩、撞墙与调试轮廓使用同一判定。近处抓取时，最大扫角限制甩动距离。目标足够远且沿途开阔时可以甩满弧长。实际脱钩速度取决于已经获得的动量与沿途碰撞，最低上抛速度为 2.5 m/s。

在正式技能 DA 中搜索 `Aim Assist Half Angle` 即可调整辅助。数值表示车头每侧的角度，范围 0～45°，设为 0 可关闭。Host 校验玩家按键时的车头，使用当时可见、处于角度范围内的车辆及其速度估算交会位置。多人同时符合条件时优先选需要修正角度最小的车，其次选交会距离较短的车。钩头射出后沿确定的直线前进，目标可以变向躲开，先遇到的实体墙会挡钩。

## 已确认规则

车辆原地制动，以按键时的实际车头为瞄准基准出钩。命中后从接触位置开始带链甩动。出钩、选择方向、甩动和正常收钩期间禁止驾驶、漂移、主动击球、再次放技能与自救。驻车用有限制动力，仍可被普通外力推开。眩晕、自救执行中、腾空或翻覆不能发动。

钩子只捕获第一辆有效车辆，普通墙／实体阻挡体阻断；球与触发区域不被抓取，返回途中没有攻击检测。同一目标同时只有一个服务器抓取归属。命中后目标获得本技能独立来源的通用 `State.Stun`，**按用户最终更正，立即掉球**；没有保球特例。抗冲击不自动免疫抓取、眩晕或技能投掷。钩中／投掷本身不扣血。

命中时锁定施法车的左右方向和甩动参考圆心。命中前已按住方向不能直接投掷：窗口内先处于中立，再第一次输入左／右开始向对应方向甩动。左／右复用原转向输入，无新 IA／IMC；客户端只提交方向、序号及技能激活身份，不上报目标或命中。窗口从服务器确认命中开始，超时释放目标、收钩；没有默认自动投掷。

甩动期间，目标保持本钩子的抓取归属和 Stun；物理移动层沿命中位置开始的平面圆弧逐渐加速，钩头全程跟随目标实际连接点，链条保持绷紧。物理线程消费完甩动阶段后，才脱钩、移除本钩子的眩晕并收钩；电墙／警车等独立来源的眩晕继续。脱钩保留实际横向速度，只提供最低上抛速度；不会先刹停再赋予固定侧向速度，也不会把墙体消耗掉的速度补回来。重力、碰撞及更高的已有上升速度继续有效。施法者直到正常收钩结束才恢复驾驶。

施放任一阶段受到实际生效的击飞、Stun、强制反弹或翻覆／自救等外部失控，立即中断：取消抓取、移除自身动作锁，钩子快速收回。普通水平推动不触发该中断，自身驻车锁也不算失控。已经甩出的目标不回滚速度。淘汰、换车、离场和销毁按来源清理双方。冷却从成功出钩开始，落空／超时／中断不返还；配置或生成失败不消耗冷却。

## 程序与 GAS 边界

- `UHALHookThrowAbility`：许可、冷却、单次技能生命周期；没有 GA Tick。
- `AHALHookThrow`：服务器扫掠、抓取、超时／中断及复制的阶段；客户端只重建铁链和钩子表现。
- `UHALHookComponent`：每个 Avatar 的唯一抓取归属、已有转向输入到方向请求的窄接口。
- `FHALHookMotion`：驻车／保持命中位置的有限平面力，以及带帧号的一次投掷。通过既有 Movement Bridge／Network Physics 历史执行，不传 ASC 或 Actor 到物理线程，不用 SetActorLocation 驱动车辆。
- 抓取 GE 与普通 Stun 共用状态 Tag，但保留独立 handle 和生命周期。普通 `ApplyStun` 只比较自己的持续效果，避免抓取尚余 1 秒时吞掉另一个来源的短眩晕。

投掷脉冲预约在命令到达后的下一权威物理帧；不假定立即动作一定早于同帧移动回调。实际内部刚体会在投掷前唤醒，有限驻车力显式访问物理线程内部数据。空闲 Hook 历史仅占一个标记位，活动时只发送对应模式数据；投掷执行租约被物理线程消费后清空当前值，历史仍保留以支持重放。短生命周期钩子的复制优先级为3，避免其在普通车辆更新之后一直被延后。

移动历史格式首轮11→12，本轮 **12→13**，Host／Client 必须同时更新并完整编译；推荐本轮实际引擎 UE5.8.3-58210709。不是新增车辆物理预测框架。

## 第二轮：带链圆弧甩动与连续脱钩（2026-11-17）

用户确认动作应为「选择方向 → 带链加速扫弧 → 沿切线脱钩飞出 → 收钩」。原先直接替换水平速度、同时解除连接的首版被本节取代；历史验证保留在文末，不能作为本轮复测。

圆心取命中时施法车的位置，甩动开始时以目标实际位置确定半径；施法车被普通外力推开不会把圆心每帧拖走。轨迹目标保持半径，实际运动由有限物理驱动完成，接触／墙体可阻挡或缩短弧线。钩头显示目标实际位置，不用理想轨迹假装目标已移动。

设半径为 R、扫角上限为 θ、弧长上限为 Lmax、时长为 T、加速指数为 p、Horizontal Speed 为 Vmax，则使用 `L = min(R*θ, Lmax, Vmax*T/p)`，θ按弧度计。进度为 `u^p`，从低速建立动量，末端不减速到零；理想末端速度为 `p*L/T`，不超过 Vmax。扫角／弧长／速度是上限，并非三个可独立保证达到的目标。物理帧量化、摩擦、阻挡和外力仍会影响实际行程及速度。放慢时间、提高加速指数或减小弧长都会影响末端速度，不会在脱钩时强行补齐到 Vmax。

甩动命令同样预约下一绝对物理帧，新增模式和几何数据进入已有历史；Actor 等待物理线程到达末帧才释放。中途施法者失控、目标失效或偏离理想路径过远时，立即取消本次驱动／抓取并收钩，保留目标当时动量，不执行额外甩出。抓取 Stun 的保险期限覆盖完整选择与甩动窗口，正常超时／结束仍主动按来源移除。

甩动开始、脱钩／收钩和中断使用可靠的离散阶段通知，同时保留状态属性给初始同步；每个阶段带递增序号，客户端忽略迟到的旧阶段。这避免短短0.3秒的甩动在延迟下被合并跳过，也防止旧包让已脱钩的链条重新接回目标。没有逐帧可靠广播，物理轨迹继续走已有历史与状态同步。

沿用已经配置好的 GA、技能 DA、材质和车型引用；无需重建资产或新增蓝图节点。完整编译并重开 Editor 后，在原 `DA_Ability_HookThrow` 的 Gameplay → Rules → Swing 中查看新增字段。旧 DA 未存储的新字段使用下面的原生默认值；本轮不覆盖团队已经调整的旧参数或保存任何已有 DA。

本轮最终 Editor_R7／Game_R2 构建通过。Native_R3 全量248项通过（246项无警告、2项带既有换车负例警告）；真实Solver左右末点约`(708.718,±245.396)`cm，半径750cm保持，脱钩前后横向速度约`(-502.497,±1540.394)`cm/s不变；中断动量和CCD墙阻挡通过。真实D3D12 Render_R1 1/1检查了实际移动钩头、最后链节和目标连接点，并保存／观察甩动两端渲染图。实际Listen普通Network_R2、Host出站注入80ms的Network_Lag80_R3，双端均各1/1、零测试警告／失败、退出0；包含甩动途中外部Stun中断、独立状态清理和脱钩连续性。详见[第二轮验证摘要](Hook_Swing_Verification_20261117.json)。

测试维护只改临时夹具：旧免疫／加速／Stun／回房测试明确使用各自所需技能，避免Car01更换生产技能后改变测试前提；PostSolve位置取本帧已求解位置，按实际结束帧取样。延迟夹具等待观察者确认首轮脱钩才开始第二轮，避免跨组属性包到达顺序影响测试编排。1376份原资产／配置／共享入口哈希一致。上述是程序验证，真人弧线幅度、节奏和连接观感仍待用户，未进行四机或实际Cook／发布包测试。

## BP／DA 配置

正式 Car10 的车辆定义 `DA_Vehicle_Car_10` 已授予 `GA_HookThrow`，该技能读取 `DA_Ability_HookThrow`。日常调参只需打开第 1 步的 DA。第 2～4 步说明其他车辆需要挂载这项技能时的配置。

1. Content Browser 打开 `/Game/Data/Abilities/DA_Ability_HookThrow`，类型应为 **HALHookThrowConfig**；所有玩法和表现调参都在这份 DA。
2. 在 `/Game/Blueprints/GA` 新建 Blueprint Class，All Classes 搜索父类 **HALHookThrowAbility**，命名 `GA_HookThrow`。Class Defaults → **Hook Throw → Skill Config** 选择上述 DA，Compile／Save。Event Graph 保持空；不用另建 GE。
3. 打开要测试的车辆 **Vehicle Definition DA**。Abilities → Version 使用 **Vehicle Definition V1**，找到唯一 `Input.Ability.Primary` 的 grant，将 Ability 换成 `GA_HookThrow`，Level 保持1；不要给同一输入同时授予两个主技能。其他配置保持原值。
4. 车辆 BP 继续引用自己的 Definition。已有 **Primary Skill Action** 和 IMC 无需改动，左／右就是原来的转向键或左摇杆。
5. 选择健康、正常站地的车辆释放主技能。钩中后先松开方向，再按左／右。超时会自动收钩，主动投掷后仍有收钩后摇。
6. 测试木桩沿用新版 `HALSkillTestDummy`，不需要添加专用蓝图事件；它继承的 Hook 接收组件和 ASC 接收抓取／眩晕／物理命令。旧 Passive 仍用于基础物理回归。

## 参数与首测默认值

下表保留原型首测基线。Car10 现用数值见文首。

| DA 区域 | 参数 | 默认／单位 | 用途 |
|---|---|---|---|
| Timing | Cooldown Seconds | 12 s | 成功出钩后冷却 |
| Gameplay → Hook | Range | 1500 cm | 最大出钩距离 |
| Gameplay → Hook | Outbound Speed／Return Speed | 2500／5000 cm/s | 出钩和收钩速度 |
| Gameplay → Hook | Hit Radius | 28 cm | 权威扫掠半径，与视觉尺寸独立 |
| Gameplay → Hook | Left Reach Extension／Right Reach Extension | 0／0 cm | 各自在基础半径之外追加的横向距离，可调 0～150 cm |
| Gameplay → Hook | Aim Assist Half Angle | 10° | 单侧搜索和发射修正上限，可调 0～45° |
| Gameplay → Hook | Outlet Offset | (170,0,45) cm | 物理根局部出钩位置；X前、Y右、Z上 |
| Gameplay → Input | Choice Seconds／Direction Threshold | 1.2 s／0.35 | 方向窗口与中立阈值 |
| Gameplay → Swing | Swing Seconds | 0.3 s | 带链甩动时长，0.1～1.5 s |
| Gameplay → Swing | Swing Angle | 30° | 扫角上限，1～80°；左右自动对称 |
| Gameplay → Swing | Swing Arc Length | 250 cm | 弧长上限，20～1500 cm，避免远距离扫动过大 |
| Gameplay → Swing | Swing Acceleration Power | 2 | 加速指数，1.2～4；越大越晚发力，末端不归零 |
| Gameplay → Swing | Swing Maximum Acceleration | 20000 cm/s² | 甩动驱动的加速度上限，1000～50000 |
| Gameplay → Throw | Horizontal Speed／Upward Speed | 1800／250 cm/s | 甩动末端速度上限和脱钩最低上抛速度；实际水平动量连续保留 |
| Gameplay → Physics | Capture Stiffness／Damping／Maximum Acceleration | 80／18／8000 cm/s² | 保持命中位置的有限力及驻车制动 |
| Gameplay → Physics | Maximum Capture Drift | 350 cm | 目标被外力推离过远则脱钩 |
| Gameplay → Interrupt | Airborne Upward Speed | 100 cm/s | 自然接触观测的腾空中断补充门槛 |
| Gameplay → Debug | Draw Bounds | false | 临时显示钩头权威范围 |
| Presentation → Assets | Chain Mesh／Hook Mesh／Metal Material | 三份新资源 | 可替换美术，组件无物理碰撞 |
| Presentation → Geometry | Link Pitch／Link Scale | 35 cm／1.9 | 链节间距与整体尺寸；放大时配合调整间距，保留可见环孔 |
| Presentation → Geometry | Hook Scale／Hook Chain Offset | 2.12／(-45,0,0) cm | 钩头大小与模型局部连接点；显示时连接点自动随尺寸缩放 |
| Presentation → Geometry | Maximum Links | 256 | 单次表现链节预算，上限512 |
| Presentation → Motion | Sag／Wobble／Wobble Frequency | 12 cm／3 cm／3 Hz | 链条弧垂和轻微扰动；抓住时自动绷紧 |
| Presentation → Motion | Enter Seconds | 0.06 s | 钩子出现的短过渡 |
| Presentation → Metal | Dark／Middle／Light Color | 冷色金属三档 | 柔和卡通配色 |
| Presentation → Metal | Light Direction／Shadow Threshold／Highlight Threshold | DA内可见 | 体积明暗方向及色阶分界 |
| Presentation → Metal | Tone Softness／Glint Strength／Glint Power／Contour Strength | 0.125／0.5／18／0.48 | 柔和三阶过渡、高光强度、集中程度、轮廓压暗 |
| Presentation → FX → Contact → Capture Sparks | System／Count | NS_BattleTop_ToonContact／14 | 成功钩中的单次卡通火花；清空 System 或将 Count 设为 0 可关闭 |
| 同上 | Size Scale／Lifetime／Speed／Color | 1／0.24 s／620 cm/s／暖金色 | 火花宽长倍率、最长寿命、外喷速度和颜色 |

参数会在每次释放时捕获快照；调整 DA 后重新释放。范围／速度／窗口还需满足总寿命不超过29秒的校验，不应把高速移动改成无限驻车。颜色、模型、命中范围分别可调，修改视觉模型不会偷偷改变命中。

**2026-11-18 美术调参。** 当前 DA 的链环与钩头共用 `M_HookThrow_ToonMetal`。生产 DA 的光向为 (0.20, -0.95, 0.25)，暗部／亮部分界为 0.12／0.69。暗钢蓝、中间钢色和冷银高光随曲面朝向分布，反光带随观察方向变化；表中 Metal 一行记录本次保存的调色值。链环交错角与钩头的末端连接由原组件计算。真人调试建议在普通比赛镜头下分别顺着屏幕横向、纵向出钩，重点看环孔、钩尖和目标轮廓能否分开。

火花复用 Car03 的卡通接触 Niagara，钩子通过自己的技能 DA 调参。服务器扫中有效车辆并成功抓取后，将钩头扫掠的实际表面接触点、法线和这一次的表现参数发给各端。火花留在命中时的世界位置，车辆甩动或中断后可自行消散。出钩落空、碰墙、收钩和抓取被拒绝都不触发。新 System 要复用本页的调参，应实现 `User.BurstCount`、`User.SizeMin/Max`、`User.LifetimeMin/Max`、`User.VelocityMin/Max`、`User.SparkColor` 和 `User.Gravity`，采用本地空间、沿局部 Z 外喷的单次爆发。

编辑器与运行时范围一致：Range 200～4000 cm；Outbound Speed 200～10000、Return Speed 500～15000 cm/s；Hit Radius 5～80 cm；Choice Seconds 0.2～3 s；Horizontal Speed 100～6000、Upward Speed 0～1500 cm/s；Cooldown 0～120 s。驻车 Damping 1～80、Capture Stiffness 0～300、Maximum Acceleration 100～50000 cm/s²。Link Pitch 8～80 cm，两个 Scale 0.3～4，Maximum Links 16～512；Sag 0～80、Wobble 0～30 cm，Wobble Frequency 0～20 Hz。三档颜色 RGB 0～4；Tone Softness 0.02～0.4，Glint Strength 0～2，Glint Power 2～80。先调投掷速度与方向窗口，再调整粗细／颜色，最后调整链节密度，避免同时改动多项而无法定位原因。

## 资源及施工约束

**2026-12-16**　钩头使用琥珀色金属与黑黄接头，链节加粗，保留深色间隔，每六节设置一道亮标。出钩时流光向外，命中选向时从目标扫回施放者，甩动时向目标增强，回收时减弱。沿用原来的链长、节距、钩头连接点和选向输入提示。

在 `DA_Ability_HookThrow → FX` 调节 `Pulse Seconds`（默认 0.34 秒）及 `Amber Strength`（默认 1，0 关闭链节亮标与流光）。各链节共用一个材质，颜色由本地依据技能阶段和经过时间计算。

新资源位于 `/Game/Assets/FX/HookThrow`：`M_HookThrow_ToonMetal`、`SM_HookThrow_ChainLink`、`SM_HookThrow_Head`。三档柔和过渡、交错的有厚度链节和收尖钩头延续卡通金属规范；Unlit 材质使用表面法线／视线的人工三阶明暗与高光，保持环境内可读性。铁链用有上限的 ISM 实例排列，钩头为独立网格；不模拟链条刚体，不让视觉组件参与攻击碰撞。

不复用／覆盖 Car06 的铁链资源或修改其技能 DA；新材质参数由本技能 DA 推入实例。替换 Mesh 时同时校准 Hook Chain Offset、Link Pitch、Link Scale 和 Hook Scale。链条不做复杂绕障碍缠绕；有效命中和墙体阻挡由服务器钩头扫掠判定。

首次制作使用 `'-run=HAL_Future_CreationEditor.HALBuildHookThrowFXCommandlet'`，默认拒绝覆盖已有资源。另加 `-RefreshMetal` 可重建已识别的 `M_HookThrow_ToonMetal` 图表，会覆盖材质中的自定义编辑，保留网格与技能 DA。日常调色直接改技能 DA。

## 验收入口

`hal.HookLog 1` 查看出钩、抓取、释放和中断；`hal.HookPhysicsLog 1` 查看实际内部物理帧、睡眠状态及投掷速度。测试结束均恢复0。原生专项为 `HAL.FutureCreation.HookThrow`，真实渲染专项为 `HAL.RenderSmoke.HookThrow`，双端为 `HAL.NetworkSmoke.HookThrow`（独立测试进程使用 `-HALHookFixture`，不在日常游戏开启）。

双端自动夹具可执行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File 'D:\HAL_Future_Creation\Tools\TestHookThrow.ps1' -EngineRoot 'D:\Program Files\Epic Games\UE_5.8' -Port 7933
```

它在各进程中创建临时隔离地面、只为出生实例替换技能授予，第一轮由客户端选左、服务器验证真实位移，第二轮由服务器施加外部眩晕验证中断；不会编辑保存的BP／地图／Definition。日志／报告在 Saved/HookThrow，进程由脚本自己创建与清理。`-HostLagMilliseconds 80`仅向Host出站注入80ms延迟，不表示实测RTT。

真人需要覆盖：左右输入和预先按住、空钩、墙角／斜坡、木桩与移动玩家、抓到持球车立即掉球、抗冲击目标、额外眩晕来源、施法者在各阶段被击飞／Stun、目标或施法者淘汰／换车／离场、延迟、特效连接点与四车同时施放的可读性。程序测试不替代这部分手感与观感验收。

## 2026-11-17 首轮工程验证（历史；不代表第二轮复测）

最终 Editor_R16／Game_R4 完整构建通过，UE5.8.3-58210709。Native_R6 全量247项通过：245项无警告，2项为既有换车负例测试警告，失败／未运行0。专项覆盖命中立即掉球、独立眩晕保留、冲击免疫目标、重复抓取、方向身份／中立规则、墙阻挡、超时、Avatar 清理、有限物理命令、单帧投掷和历史序列化；空闲 Hook 历史增加量断言为1bit。

Render_R2 使用真实 D3D12 离屏渲染，1/1、零测试警告／失败，观察了交错链节与钩头、三阶金属像素以及收钩。Network_R8 实际 Listen 双端各1/1、零测试警告／失败；Host／Client 观察到约452.92／452.33 cm的向左位移。Network_Lag80_R1 同样双端各1/1；Host 出站注入80ms，观察到452.93／461.76 cm，不能解释为实测RTT或固定投掷距离。投掷由真实内部物理帧执行，横向目标1800 cm/s、最低上抛250 cm/s，地面摩擦与碰撞仍会改变行程。外部 Stun 中断第二次捕获、双方清理和无额外扣血均通过。

早期失败保留在本地日志：原生夹具帧确认与提前销毁清理、物理力使用 External API、空闲历史的带宽负担、同帧回调时序漏投掷，以及低频 PlayerState 短 Stun 未被观察到；这些问题均已修正并重新验证。现在 Stun 起止调用 ForceReplication，使普通 Stun 与钩取都能及时同步，玩法持续时间不变。详见[可同步验证摘要](Hook_Throw_Verification_20261117.json)。

保护检查：除新增文档白名单的 `.gitignore` 外，开工时1370份已有资产／Config／uproject／共享启动入口哈希不变，包含用户已修改的测试地图与新增 Car08 GA。仅新增本技能的4份资源。尚未进行团队真人手感／技能车型接线、四机压力与 Cook／发布包验证；当前为可接线测试的首版，不表示最终美术验收。
