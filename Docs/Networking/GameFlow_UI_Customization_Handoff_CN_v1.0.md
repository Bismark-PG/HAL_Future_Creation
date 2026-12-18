# Game Flow UI 定制开发交接说明 v1.0

日期：2026-11-06。依据当前 `main/328b78e` 的 C++ 接口，覆盖 GF-1～GF-7 及相机输入边界修复。面向制作 UMG／Widget Blueprint 的团队成员。

2026-12-13 补充：现有练习菜单的美术替换以[第 11 节接口基线](#practice-menu-baseline-20261213)为准；该节已核对保存的正式资产，不沿用早期建议名称。

**交付目标：替换界面布局、素材、动画与显示文案，沿用现有创建房间、选车、开赛、观战和结算逻辑。** 本文没有创建或修改任何 Widget Blueprint、DA 或地图；下文 WBP 名称是建议名称，需要团队在 Editor 中创建并接线。

## 1. 先理解页面与代码的关系

玩家流程为：

```mermaid
flowchart LR
    A[入口待机] --> B[创建或加入房间]
    B --> C[选车与确认]
    C --> D[练习与等待 Host]
    D --> E[转场与全员载入]
    E --> F[开局倒计时]
    F --> G[正式比赛]
    G --> H[淘汰后观战]
    G --> I[结算]
    H --> I
    I --> C
```

练习／比赛中还可打开本地菜单；连接失败、主动离房或 Host 离开时回到入口。**本地菜单不暂停服务器比赛。**

目前只有 **三个顶层 Widget 配置槽**。选车、载入、比赛 HUD、观战与结算是 Room Widget 的不同显示状态，并不是各自独立的配置槽。可以将这些面板拆成子 Widget 交给不同成员制作，再由 Room Widget 组合。

GameInstance 在每台电脑上各有本地实例，由 C++ 为当前本地玩家管理界面。WBP 资产可共用，不需要每辆车复制一份，也不复制 Widget 到其他电脑。UI 只读 View、提交语义动作；服务器继续决定玩家名单、车型、比赛阶段与胜负。

## 2. 顶层 Widget 在哪里配置

打开 Content Browser 中现有资产：

`/Game/Blueprints/Network/BP_MVPB_NetworkGameInstance`

进入 **Class Defaults → Front End → Screens**：

| 配置项 | 必须继承的 C++ 父类 | 建议新建资产 | 使用范围 |
|---|---|---|---|
| **Entry Screen Class** | `HALArcadeEntryWidget` | `WBP_GF_Entry` | 待机、创建／加入、连接中及连接错误 |
| **Room Screen Class** | `HALPracticeRoomWidget` | `WBP_GF_Room` | 选车、练习 HUD、载入／倒计时、比赛 HUD、观战、结算与返房过渡 |
| **Pause Screen Class** | `HALPracticeRoomWidget` | `WBP_GF_Pause`，可选 | 已确认玩家在 Open／Playing 中打开本地菜单时的独立布局 |

Pause 可以继承自定义 Room WBP，也可以直接继承 `HALPracticeRoomWidget`，不强制两者互相继承。Pause 为空则继续用 Room；Room／Entry 为空则使用现有原生界面。

配置了有效 WBP 后，使用其 **Designer 整体布局**，不会再叠加原生选车布局。有效但 Designer 为空的 WBP 会显示空内容；它不会自动回退，务必先做好最小可用界面。

注意以下入口差别：

| 内容 | 配置位置／说明 |
|---|---|
| 当前项目使用哪个 GameInstance | Project Settings → Maps & Modes → Game Instance Class；现有工程配置为 `BP_MVPB_NetworkGameInstance` |
| 正式入口地图 | 项目默认地图与正式 GI 的 Entry Map Path 使用 `/Game/Maps/GameScene/M_MainEntry` |
| Host 创建房间后进入哪里 | GI → Network Menu → Match Map Path；完整 GF 流程应进入 `/Game/Maps/MVPB_PracticeRoom`，不要因字段名 Match 就改成正式比赛图 |
| Host 开始后的正式比赛图 | 实际房间 GameMode 的 Room Config DA → Round Travel → Match Map；现有正式流程为 `MVPB_Match` |
| 品牌与原生主题 | GI → Front End → Front End Config，类型 `HALFrontEndConfig`，见第 7 节 |
| 人数、比赛时长与倒计时 | 实际 GameMode → Class Defaults → Room → Room Config，类型 `HALRoomConfig`；这些不是 UI 配置 |

以上地图字段只用于核对现有流程，UI 制作不要求改地图或房间规则。必要时从地图 **World Settings → GameMode Override** 打开实际使用的 GameMode，检查它引用的 Room Config。

旧的 `Menu Widget Class`、`Use Native Arcade Entry` 不再是新入口接线位置。`Match Lobby Widget Class` 与现有 `WBP_MVPB_NetMenu`／`WBP_MVPB_MatchLobby` 属于早期网络测试入口，不承担本交接中的新 Room View 接口。不要只把普通 UserWidget 或旧 NetMenu 填到上述三个槽里。

## 3. 每个界面的意义与显示依据

下表中的字段来自第 5 节的只读 View。`Phase` 是房间阶段，`LocalPhase` 是本人的选车／车辆准备阶段，二者不能混用。

| 界面 | 玩家在这里做什么 | 所属顶层 Widget／显示依据 | 主要内容与操作 |
|---|---|---|---|
| 街机待机页 | 看标题／宣传，开始操作 | Entry；`bAttract=true` | 开始按钮调用 `Open Connections` |
| 创建／加入页 | 创建房间、搜索局域网或输入 IPv4 加入 | Entry；`bAttract=false` | 列表显示主机名、IPv4、游戏端口和人数。玩家确认某一行后才连接，只有一间也需要确认 |
| 连接中／加入失败 | 等待结果、取消或重试 | Entry 的 `ConnectingPanel` 与房间浏览器 | 连接中显示取消；加入失败时由房间浏览器说明原因，保留重试入口 |
| 主菜单异常提示 | 了解建房失败、房主关房、意外断线或加载失败的原因 | Entry 的 `RoomStatusText` | 保持独立于连接面板，默认隐藏。加载画面结束后显示日语提示，时长由 `Main Menu → Feedback → Room Status Seconds` 控制，默认 4 秒。主动退出或取消时不提示 |
| 房间与选车页 | 查看四席位、选择车型、确认进入练习 | Room；通常 `Phase=Open` 且 `LocalPhase=Selecting`；`PreparingAvatar` 显示车辆准备中 | 车型卡片、静态预览、确认、状态文字；按 `bCan…` 启用按钮 |
| 练习 HUD／等待 Host | 已确认者驾驶练习，等待开赛 | Room；`Phase=Open`、`LocalPhase=Ready`，驾驶时 `bMenuVisible=false` | 本人编号／颜色、房间人数、操作提示；练习不扣血；Host 在菜单中满足条件后开始 |
| 本地菜单 | 继续、练习时取消确认换车、Host 开始或离房 | Pause（已配置时）或 Room；`bMenuVisible=true` 且阶段允许 | 各按钮跟随能力字段；比赛继续计时，不做本地 Set Game Paused |
| 图内载入／等待玩家页 | 等所有参赛者完成实际载入 | Room；`Phase=Loading` | `LoadedPlayers / ExpectedPlayers`、`Status`；人数不是磁盘载入百分比 |
| 开局倒计时 | 同步准备开赛 | Room；`Phase=Countdown` | `CountdownRemaining`；UI 只显示，不自行宣布 Playing |
| 正式比赛 HUD | 查看剩余时间、存活状态和身份 | Room；`Phase=Playing`、非结算 | `MatchRemaining`、本人编号／颜色、`Match.Players` 的生命状态；本地菜单打开时仍可按设计保留部分 HUD |
| 淘汰提示／观战页 | 被淘汰后观看其他存活玩家 | Room；`bSpectating=true` | `SpectatedNumber`、上一辆／下一辆；**观战面板不能只放在 `bMenuVisible` 控制的面板下面** |
| 结算页 | 查看胜者、各玩家结果并等待统一返房 | Room；`bShowResults=true`／`Phase=Results` | `Match.Players`、`ResultSummary`、`ResultsRemaining`；Host 可在允许时提前返房，所有人可离房 |
| 返房／离场过渡 | 等待服务器返回准备房或入口 | Room 的 `Phase=Returning` 或 C++ 转场提示 | 收起旧阶段可操作按钮，显示状态；下一图由流程代码打开 |

**跨 World 的阻塞加载提示是例外：** 当前由 `HALNetworkPresentation.cpp` 生成原生 Slate 遮罩，不是 Room WBP，也没有 `Loading Screen Class`／`Results Screen Class`／`Spectator Screen Class`。Room WBP 可定制新 World 中的 Loading／Countdown 页面；不能靠普通 WBP 动画保证阻塞加载时持续播放。需要完整品牌化阻塞加载幕时，另交 C++ 任务扩展现有入口。

显示优先级建议：先处理房间不可用／元数据未就绪，再优先 Results、Loading／Countdown／Returning，其次 Open／Playing 中的真实菜单，最后驾驶／观战 HUD。结算开始时收起旧选车／观战操作。`bSpectating` 可能在 Results 仍为 true，应以 Results 面板为主要显示。

`Inactive`／`Unassigned` 用等待占位；兼容路径中的 `Locked` 可显示名单已锁定及 Status，不把 Locked 当作已经进入正式 Playing。

## 4. 在 Editor 中创建和接线

### 4.1 建立三个根界面

1. 从当前已编译的项目创建，例如 `/Game/UI/GameFlow/`。右键 **User Interface → Widget Blueprint**，在父类列表中选择第 2 节对应的 HAL 类；不要使用默认 `UserWidget` 作为顶层流程页面父类。
2. 在 **Class Settings → Parent Class** 再核对一次父类。需要脚本设置的文字、Image、Button、面板勾选 **Is Variable**。
3. 先做能操作的占位界面，再替换素材。Room 建议包含 `SelectionPanel`、`HUDPanel`、`LoadingPanel`、`SpectatorPanel`、`ResultsPanel`；可通过 WidgetSwitcher／Overlay 组合。
4. 入口添加 **Receive Entry View**，Room／Pause 添加 **Receive Room View**。可在 Overrides 或右键搜索对应 Event；Break 输入结构后调用自己的表现函数，例如 `RefreshVisuals(View)`。
5. Event Construct 可读取一次继承的 **Get Entry View／Get Room View** 初始化；之后由 Receive 事件更新。初期数据可能尚未复制到达，要显示等待占位。
6. 连接按钮 OnClicked 到第 6 节的继承函数。Button 的 Is Enabled 跟随 View 能力字段。切换可交互面板后调用 **Set Menu Focus Target**，指定当前页有效按钮。
7. Compile／Save 新 WBP。打开第 2 节的 GI，在三个 Screens 槽中指派 WBP，Compile／Save GI。先只配置 Entry，验证后配置 Room，最后按需增加 Pause。
8. 从 **M_MainEntry** 新开会话验证。顶层页面由 C++ 创建、加入视口与销毁。

WBP 的子面板／卡片可以继承普通 UserWidget，由父界面传显示数据、子控件通过本地事件通知父界面。比如车型卡片只回传 `VehicleId`，由 Room 根调用 `Select Vehicle By Id`。不用让每张卡片直接找 GameMode、创建车辆或请求网络旅行。

### 4.2 两段最小连接示例

正式入口提供两个加入按钮。

```text
JoinButton.OnClicked
  → Search Local Rooms
  → 等待 1.8 秒收集可加入的房间
  → 玩家点击房间行或按确认键 → 连接该行的地址和游戏端口

ManualIPButton.OnClicked（父类绑定）
  → Open Manual Address → 输入 IPv4 → 回车或「参加」

Receive Entry View(View)
  → MessageText.SetText(View.Message)
  → Host／Join／ManualIPButton 在空闲的连接菜单中可用
  → CancelButton：连接中显示
```

房间界面：

```text
Receive Room View(View)
  → 按 Phase／LocalPhase／bShowResults／bSpectating 更新面板
  → ConfirmButton.Enabled = View.bCanConfirm
  → StartButton.Enabled   = View.bCanStart
  → SelectedImage.SetBrushFromTexture(View.LoadedPreview)，为空时显示占位

ConfirmButton.OnClicked → Confirm Selection
StartButton.OnClicked   → Start Room Match
```

Receive 事件会在状态变化时重新推送；剩余时间变化也会触发更新。不要每次通知都重建卡片列表、重播进场动画或抢焦点。车型按 `VehicleId`、席位按 `Seat` 更新；动画按阶段／RoundId 的真正变化触发。蓝图不需要 Tick 查询所有玩家。

## 5. View 数据怎么用

蓝图显示名通常会将 `bCanStart` 显示为 `Can Start`；下面保留源码名方便核对。

### 5.1 Entry：FHALEntryView

| 字段 | 用途 |
|---|---|
| `bAttract` | 待机页／连接表单切换 |
| `bConnecting` | 请求进行中；禁用重复创建／加入，显示取消 |
| `Message` | 连接状态、非法地址、失败／断开原因 |
| `LastHostAddress` | 初始化地址输入框；不要每次 Receive 都覆盖玩家正在输入的文字 |

### 5.2 Room／Pause：FHALRoomView

| 字段组 | 用途 |
|---|---|
| `bRoomAvailable`、`bCatalogLoaded`、`Status` | 数据等待、占位与错误反馈 |
| `Phase`、`LocalPhase`、`bMenuVisible` | 页面状态与本地菜单显隐；不要根据 Physics Ready、眩晕或 HP 自建另一套输入切换 |
| `bHost`、`LocalNumber`、`LocalColor` | 本人身份与 Host 标识 |
| `bRequestPending` | 请求等待反馈；不能立即假设服务器已经接受操作 |
| `bCanSelect / bCanConfirm / bCanCancel / bCanStart` | 选车、确认、取消和Host开赛按钮的启用依据 |
| `bCanResume / bCanReturnToRoom / bCanLeave` | 继续、全员返房与本人离房按钮的启用依据 |
| `Vehicles` | 目录里的可用车型：VehicleId、DisplayName、Description、软引用 Icon／PreviewImage；不要按现有 BP 文件数量硬编码列表 |
| `SelectedVehicleId / SelectedVehicleName / Description / LoadedPreview` | 服务器认可的当前选车及异步加载的预览；LoadedPreview 为空时显示占位 |
| `Seats` | 固定四项，Seat 从 0 开始、Number 从 1 开始；含占用、本地／Host、玩家名、颜色、车型、阶段与已载入标记 |
| `MinimumPlayers` | 当前服务器配置给出的开局门槛；不在 UI 写死为四人 |
| `LoadedPlayers / ExpectedPlayers / CountdownRemaining / RoundId` | 正式开赛载入进度、共享倒计时、本局标识 |
| `MatchRemaining / ResultsRemaining` | 正式比赛及返房剩余秒数；由服务器截止时间派生，可 Ceil 后格式化显示 |
| `bSpectating / SpectatedNumber / bCanCycleSpectator` | 观战面板、当前目标与切换按钮；Number=0 表示场地兜底视角 |
| `bShowResults / ResultSummary / Match` | 结算页与完整比赛参与者数据 |

**菜单显隐只控制对应 MenuPanel，不要把整个根 WBP 隐藏。** Room 根还需要显示比赛 HUD／观战；自定义界面不会由 C++ 替你摆放这些内容。

### 5.3 Match.Players 与结算

每项为 `FHALRoundParticipant`：`PlayerKey`、`Number`、`PlayerName`、`Color`、`VehicleId`、`Life`、`HP`、`MaxHP`、`bWinner`。结果使用值快照，玩家离房后也能继续显示，不依赖旧 Pawn。

| 值 | 建议显示 |
|---|---|
| `Life=Alive` | 仍存活／完赛存活 |
| `Life=Eliminated` | 已淘汰 |
| `Life=Forfeited` | 已退出／弃权 |
| `bWinner=true` | 胜者；可能有多人，不能只取第一项 |
| `Match.Reason=LastSurvivor` | 最后存活获胜 |
| `TimeExpired` | 时间到，按剩余绝对 HP 判定，可能并列 |
| `NoSurvivors` | 无人生还／平局 |
| `Aborted` | 本局中止，不显示虚构冠军 |

Playing 中此列表由服务器更新；Results 后结果锁定。返准备房可能保留上一局结果数据，因此**不要仅看 Match 非空就再次显示结算**，应使用 `bShowResults`。返房后确认清除，重新选车确认后才能再开局。

## 6. 按钮绑定速查

以下都是继承函数，目标为当前根界面 Self；涉及房间／比赛规则的请求仍由服务器检查，焦点／观战切换等本地表现动作由本地代码处理。

| 界面／按钮 | 蓝图调用节点 | 数据／权限 |
|---|---|---|
| 入口开始 | `Open Connections` | 切到创建／加入表单 |
| 创建房间 | `Host Room` | 非 Connecting 时可点 |
| 搜索房间 | `Search Local Rooms` | 正式按钮「ルームを検索」。单房和多房共用选房页，均支持鼠标、方向键及手柄确认 |
| 手动加入 | `Open Manual Address`、`Join Room` | 正式按钮「IPv4 で直接参加」直接打开输入页。Designer 的 `ManualIPButton` 由父类绑定一次；自制按钮可调用 `Open Manual Address`。已有输入框可直接把数字 IPv4 传给 `Join Room`，使用 UDP 7777 |
| 取消连接 | `Cancel Connection` | 连接进行中 |
| 车型上一项／下一项 | `Cycle Vehicle` | Direction = −1／1；`bCanSelect` |
| 指定车型卡片 | `Select Vehicle By Id` | 当前目录的 VehicleId；`bCanSelect` |
| 确认并练习 | `Confirm Selection` | `bCanConfirm` |
| 取消确认／重新选车 | `Cancel Selection` | `bCanCancel`；通常只在 Open，UI 不自行销毁旧车 |
| Host 开始比赛 | `Start Room Match` | `bCanStart`；其他玩家不显示为可操作 |
| 继续 | `Resume Driving` | `bCanResume`；观战时文案可写“继续观看”，不要假定一定有 Pawn |
| 离开房间 | `Leave Current Room` | `bCanLeave`；Client 比赛中退出为弃权，Host 离开则全员回入口 |
| 提前返准备房 | `Return To Room` | `bCanReturnToRoom`；结算时 Host 可提前返回，Playing 中开发中止也以能力字段为准 |
| 观战上一辆／下一辆 | `Cycle Spectator` | Direction = −1／1；`bCanCycleSpectator` |
| 通用返回键／返回按钮 | `Request Menu Back` | 使用现有返回语义；它不是直接离房或回入口 |
| 页面默认焦点 | `Set Menu Focus Target` | 传当前页面可见、启用且可聚焦的按钮／控件 |

`Host Room / Join Room` 返回 true 仅表示本地接受请求，**不代表已经成功进房**。等待 View／实际页面转换，不在 true 分支再自行打开地图或新建房间页。

`Return To Room` 与 `Leave Current Room` 意义不同：前者是 Host 请求全员返准备房，后者是本人离开／Host 结束房间。ResultsRemaining 到零时服务器会自动返房，WBP 不需要 Delay 后调用任何地图函数。

## 7. 文案、图片与规则分别在哪里改

| 内容 | 编辑位置 | 注意事项 |
|---|---|---|
| 自定义排版、字体、动画、按钮皮肤 | 新 WBP 的 Designer／表现图表 | 属于 UI 成员工作 |
| 原生回退的标题、副标题、Logo、Background、Accent | `HALFrontEndConfig` DA，引用到 GI 的 Front End Config | 可选创建，如 `DA_FrontEnd_Default`；自定义 WBP 不会自动套用这些素材 |
| 自定义 WBP 复用同一品牌 DA | 在 WBP 增加 `HALFrontEndConfig` 类型引用，指定同一资产，读其 BlueprintReadOnly 字段 | 当前 View 没有品牌字段，GI 的 GetFrontEndConfig 是 C++ 方法，不要求在蓝图寻找同名节点 |
| 车型名、介绍、Icon、PreviewImage | `/Game/Data/Gameflow/DA_VehicleCatalog_Default` → Vehicles；以实际 Room Config.Catalog 为准 | 选车卡片从 View.Vehicles 消费；可以多人同车型，不自行排他锁定 |
| 预览图 | 优先 PreviewImage，缺失时 Icon，均缺失用占位 | C++ 已异步提供当前选中车型的 LoadedPreview；卡片软引用如另行加载须处理迟到结果 |
| 展示四人／开发单人开赛 | 实际 Room Config → Rules → Profile：Exhibition／Development | UI 读取 MinimumPlayers；不是加一个“准备”按钮或改 PIE 人数解决 |
| 比赛时长、结果停留时间、开赛倒计时 | Room Config 的 Match Rules／Round Travel | 默认规则分别300秒／8秒／3秒，保存值可调整；UI 不决定截止时间 |

目前预览是静态图片，不自动生成 3D 展台车辆。`Vehicles` 也不提供完整技能／Buff 展示模型；若需动态 3D 预览、技能冷却列表或物品栏，应单独明确数据接口再扩展，不在 WBP 复制玩法规则。

配置自定义 Room 后，原生 `NativePaint` 不再绘制测试用车顶编号／血条。这不是资产丢失；需要正式血条时，由团队补对应表现。现有 Health 组件有只读 `Get Current HP / Get Max HP` 与 `On Health Changed`；绑定当前 Avatar 并在换车／销毁时解除。Match.Players 适合比赛名单／结果，不能不看阶段就当作练习车的实时健康来源。现有 Debug HUD 仍是独立调试界面，不等于生产比赛 HUD。

## 8. 焦点、输入和生命周期约定

- Button 保持 Is Focusable；使用 UMG 原生 Navigation 配置上下左右／Tab／手柄导航。自定义 Designer 中，C++ 不代替你生成完整焦点路径。
- 搜索过程中、有结果和空列表时均可点「IP を手動入力」。手动输入页的返回键回到来源页。加入失败后自动恢复选房页，显示失败地址、端口和原因，并把焦点放回可重试的房间或地址。再搜索会更新列表。
- 切 WidgetSwitcher 页面后更新 Set Menu Focus Target。不要在每次倒计时通知中强行设置焦点，或持续将地址输入覆盖为 LastHostAddress。
- Esc／手柄B／Start 的返回语义由父类处理。自制二级面板可先在 On Preview Key Down 关闭自己并返回 Handled；未处理的键返回 Unhandled，继续父类逻辑。通用返回不等于退出整个房间。
- 练习／Playing 打开独立 Pause 时可能重建顶层实例；关闭后重新创建／切回 Room。选车结果、比赛状态不得只存在 WBP 内。观战时可能没有当前 Pawn，所有 Pawn／组件访问先判有效。
- 通过 Receive 事件驱动显示。UI 不调用 Set Input Mode、不清空 IMC、不根据 Movement Ready／Stun 切输入模式、不手动 ResetCamera。现有 C++ 已处理这条边界，重复实现会重新引入镜头缩近问题。
- 不自行移除顶层流程 Widget、调用 Open Level／ServerTravel、Spawn驾驶Pawn、写HP／Ready／Phase／胜者。可以创建／更新当前页面内部的纯表现子控件。
- 失焦／回焦、换车、跨图都会清理本地输入或替换绑定；不要保存旧 World 的 Pawn／Widget 引用到下一局。用 RoundId／阶段变化清理本局展示缓存。
- 以1280×720等设计尺寸做排版即可，使用锚点、DPI缩放与Safe Zone适配，Canvas不要求与所有玩家的实际分辨率逐像素一致。验收还需覆盖其他宽高比；不要为UI强行锁定团队游戏分辨率。

## 9. 建议分工与验收顺序

1. **入口负责人**：待机、创建／加入、连接中、取消和错误显示；先独立交付 WBP_GF_Entry。
2. **房间负责人**：Room 根／状态分发、车型卡片、四席位、练习 HUD；卡片／席位可拆给其他成员。
3. **比赛展示负责人**：Loading／Countdown、比赛 HUD、观战／淘汰提示、结果面板，作为 Room 子界面接入。
4. **菜单负责人（可合并）**：可选独立 Pause，处理继续、换车、Host 开始、返房／离房以及焦点。
5. 由一个整合者指派 GI 的三个 WBP 引用。WBP／DA／地图是二进制资产，避免多人同时改同一个根 WBP 或 GI；共享视觉部件优先各自独立资产后整合。

最低验收清单：

- [ ] 三槽全空仍可使用原生界面；逐个配置 Entry／Room／Pause 均能独立运行。
- [ ] 从 Entry 创建／加入；非法 IPv4、连接取消、失败后重试均显示原因，输入框和按钮焦点正常。
- [ ] 四席位、同车型、确认／取消确认、车型预览缺图／加载中，客户端显示跟随服务器最终结果。
- [ ] Development 一人可走完整流程，Exhibition 要求四人；未初始化／尚未确认者不会被UI提前当作就绪。
- [ ] 练习开关菜单、继续、Host 开始；Loading／Countdown 禁止绕过服务器屏障，正式Playing计时正确。
- [ ] 练习及Playing反复撞电墙、临时Recovery、失焦／回焦、鼠标／键盘／手柄切换，不自行切菜单或重置相机。
- [ ] 三人以上测试持续观战、目标退出／淘汰自动切换；两人淘汰一人可能直接结算，不误判观战失效。
- [ ] 结算含多胜者／平局／弃权；Client不能替Host提前返房；自动返房后重新确认再开局，旧结果不遮住选车页。
- [ ] Client在结算离房后可从同一进程重新加入Open房间；Host离开则其他人回入口并看到原因。
- [ ] 开始后加入被拒、房满被拒；超长名字、窄屏／窗口缩放、子面板返回、焦点与装饰层命中正常。
- [ ] 打包后新WBP、图片及软引用资源都可加载；独立进程／真实多机复验。

展出联测时四端都从正式标题页开始，一端选「ルームを作成」，其余三端选「ルームを検索」，再确认主机所在行。发现使用 UDP 47777，加入使用游戏实际监听的端口。游戏绑定单张网卡时，发现回复从同一 IPv4 地址发出。游戏监听全部网卡时，回复使用到该客户端的出站地址。仅回环监听的房间可在本机手动直连。仅开放、尚有空位的兼容练习房会应答。

## 10. 提交与后续查阅

UI 成员提交新 WBP／图片／字体及实际修改的 GI／品牌 DA／Catalog 等引用资产；不提交 Binaries、Intermediate、Saved 或引擎缓存。新增美术只应改显示元数据，不覆盖车型操控／物理调参。提交中说明本次覆盖的面板、按钮接口与实际测试阶段。

进一步细节：

- [原GF-5 Widget接口](GF5_Widget_Blueprint_Interfaces_CN_v0.1.md)：Designer替换、事件与焦点机制；其中GF-7之前“无结算”等历史范围不代表当前功能缺失。
- [GF-7实施与验收](GF7_Match_Loop_Implementation_CN_v0.1.md)：比赛、观战、结算和自动返房。
- [相机输入边界](../Presentation/MVPB_Camera_Input_Boundaries_CN_v0.1.md)：菜单／首次初始化与临时物理恢复的分工。
- 源码核对入口：`HALNetworkGameInstance.h/.cpp`（三个Screen槽／页面生命周期）、`HALFrontEndViewTypes.h`（View）、`HALArcadeEntryWidget.h`、`HALPracticeRoomWidget.h`（事件与动作）、`HALRoomWidgetInterface.cpp`（View组装）、`HALRoundMatchTypes.h`（结果快照）、`HALMenuWidgetBase.h/.cpp`（焦点／返回）。

本文件是基于当前源码的团队接线说明，不是新增UI功能的施工或验收记录。后续新增独立页面槽或View字段时应同步维护本文与项目状态入口。

<a id="practice-menu-baseline-20261213"></a>

## 11. 练习菜单美术替换接口基线（2026-12-13）

基点 `main/e2199a1`，UE 5.8.3-58210709。已通过 Editor 只读加载核对正式菜单及关联资产，并与当前 C++ 对照。本节记录已保存的接口与行为，不代表本次已经完成 PIE、真实手柄或多人运行验收。美术改版尚未实施。

### 11.1 资产与对外契约

正式资产为 `/Game/UI/GameFlow/Screens/PreMatchFlow/WBP_GF_PracticeMenu`，直接父类是普通 `UserWidget`，不是 `HALGameFlowScreenWidget`。当前菜单通过普通蓝图函数和事件分发器与 Room 协作，不使用通用 `Actions` 映射。

`/Game/UI/GameFlow/WBP_GF_Room` 是菜单唯一的直接包引用方，以 `PracticeMenuWidget` 持有菜单实例。Room 的父类为 `HALPracticeRoomWidget`；Room 的直接包引用方为 `/Game/Blueprints/Network/BP_MVPB_NetworkGameInstance`。保留原菜单资产及 Room 的实例引用可维持现有页面入口。

以下对外名称、参数与语义是替换美术时的兼容基线：

| 接口 | 当前契约 |
|---|---|
| `ApplyView(View)` | 输入 `FHALRoomView`，刷新按钮可用性和房主开赛入口显隐 |
| `GetDefaultFocusTarget()` | 输出 `FocusTarget`，类型为 `Widget`；当前返回继续按钮 |
| `OnStartMatchRequested` | 无参数事件分发器，请求开始比赛 |
| `OnResumeRequested` | 无参数事件分发器，请求关闭菜单并继续驾驶 |
| `OnChangeVehicleRequested` | 无参数事件分发器，请求取消确认并返回选车 |
| `OnLeaveRequested` | 无参数事件分发器，请求离开房间 |

当前菜单没有 `SetScreenActive` 函数，也没有第五个设置事件分发器。不要把通用页面契约或新的父类当作已存在的资产接口。

### 11.2 五项功能的现有行为

| 功能 | 当前控件／入口 | 现有处理接口 | 必须保留的规则 |
|---|---|---|---|
| 开始比赛 | `StartMatchButton`，通知 `OnStartMatchRequested` | Room 的 `StartRoomMatch()` → Controller 的 `RequestStartMatch()` | 仅房主显示；按 `bCanStart` 启用。服务器继续检查人数、所有玩家就绪、阶段和配置 |
| 继续 | `ResumeButton`，通知 `OnResumeRequested` | `ResumeDriving()` → `ToggleRoomMenu()` | 按 `bCanResume` 启用；关闭本地菜单、恢复驾驶，不重新确认或生成车辆 |
| 手柄驾驶方式 | C++ 运行时加入的 `DrivingModeButton` | `ToggleDrivingOption()` → 本地玩家的 `HALDrivingControls::Toggle()` | 练习房开放期间允许切换方向盘／画面方向；保存本地偏好，正式比赛锁定。当前不是独立设置页面 |
| 更换车辆 | `ChangeVehicleButton`，通知 `OnChangeVehicleRequested` | `CancelSelection()` → `CancelRoomConfirmation()` | 按 `bCanCancel` 启用；服务器取消 Ready、清理当前练习车辆并回到选车，不离开房间 |
| 离开房间 | `LeaveButton`，通知 `OnLeaveRequested` | `LeaveCurrentRoom()` → Controller 的 `LeaveRoom()` | 按 `bCanLeave` 启用。Client 返回入口；Host 关闭房间并通知其他玩家返回入口 |

四个已保存的按钮是普通 `UButton`。`ApplyView` 只控制这四项；驾驶方式按钮的文本和可用性由 C++ 单独刷新。菜单重做为五个按钮组件时，需要适配内部类型和驾驶方式入口，同时保持上述请求语义。

### 11.3 显示、输入与焦点基线

- 练习中，Room 在房间可用、`Phase=Open`、`LocalPhase=Ready`、`bMenuVisible=true`、非结算时显示菜单；其他练习状态收起菜单。驾驶 HUD 与菜单互斥，返回选车依据服务器更新后的玩家阶段。
- Controller 支持 Esc、Tab（排除 Alt+Tab）和手柄 Menu 打开／切换菜单；菜单返回由既有 Esc／B／Menu 处理。开关菜单不暂停服务器世界。
- 打开菜单时 C++ 接管本地菜单输入并停止驾驶输入；关闭后恢复游戏输入。美术改版不自行建立第二套 Input Mode 或驾驶输入切换。
- 当前默认焦点为继续按钮。Room 在菜单新出现时安排焦点，并在短暂延迟后确认菜单仍显示，再把用户焦点交给默认目标。
- 当前保存菜单没有自定义焦点选中外观逻辑。改版需要为新按钮建立随焦点变化的选中表现；本轮未以真实手柄复现或验收该表现问题。
- 当前资产还用于正式比赛中的兼容菜单路径。Playing 时可以继续／离房，开赛和换车不可用，驾驶方式锁定；因此美术替换后的回归范围也包括比赛菜单。

### 11.4 核对范围与后续验收

本次核对了菜单父类、事件图、两个普通函数、四个分发器、Room 的绑定与显示逻辑、资产引用关系和五项功能的 C++ 处理路径。175 份受保护的界面资产、网络蓝图及配置前后内容一致；四个读取的蓝图加载时均为 `BS_UP_TO_DATE`。未修改或保存蓝图，未重新编译 C++ 或蓝图。

改版后应按此基线复验练习中开关菜单、默认继续焦点、五项功能、Host／Client 权限差异及正式比赛菜单。真实手柄选中效果、实际离房转场、多人和打包验收仍待执行。此前项目状态中记录的返回标题加载界面 UMG 断言，本轮没有复测，不记为已修复。

<a id="menu-button-widget-20261213"></a>

## 12. 通用菜单按钮 C++ 父类（2026-12-13）

`UHALMenuButtonWidget` 为手工制作的 `WBP_GF_MenuButton` 提供共用交互。容器中的五个按钮使用同一 WBP 类的不同实例，各自配置内容。按钮只转发点击，不决定开赛、换车、驾驶方式或离房规则；第 11 节的菜单对外契约保持。

所需绑定为 `BTN_ClickArea`（Button）、`HB_Content`（HorizontalBox）、`TXT_ActionName`（TextBlock）及 `IMG_NormalPlate`、`IMG_SelectedPlate`、`IMG_SelectedAccent`、`IMG_SelectionMarker`、`IMG_FunctionIcon`（Image）。中间的 Overlay／SizeBox 层级不影响绑定。实际焦点由启用 `Is Focusable` 的内部 Button 承接，外层 UserWidget 不增加第二个导航停靠点。

| 配置／接口 | 功能 |
|---|---|
| `ActionName`／`SetActionName` | 实例显示文字，运行时也可更新 |
| `FunctionIcon`／`SetFunctionIcon` | 实例图标贴图；不改变作者设定的图标尺寸，空值隐藏图标但保留占位 |
| `NormalContentColor` | 正常／禁用状态的文字与功能图标颜色，默认白色 |
| `SelectedContentColor` | 选中时的文字与功能图标颜色，默认 `#2D243F` |
| `DisabledContentOpacity` | 禁用时内容透明度倍率，范围 0～1，默认 0.45 |
| `PreviewState` | Designer 预览 Normal／Selected／Disabled；不改变游戏中的实际状态 |
| `OnClicked`／`OnNativeClicked` | 分别供蓝图和 C++ 接收一次按钮激活 |
| `GetFocusTarget()` | 返回内部 Button，供容器既有焦点接口使用 |
| `IsButtonSelected()` | 只读查询当前选中表现 |
| 继承的 `SetIsEnabled` | 同步禁用内部 Button，使其不能点击或参与导航 |

正常与禁用时使用普通底板；选中时显示选中底板、右侧装饰和左侧标记。未显示的底板使用 Hidden 保留布局占位，避免不同宽度的素材导致菜单行跳动。底板贴图、Tint、字体、字号、间距和 SizeBox 尺寸由作者保留；C++ 只管理状态显隐、内容颜色和禁用透明度。

键盘／手柄的实际用户焦点驱动选中表现。鼠标进入或真实移动到按钮时，将同一本地玩家的焦点移至内部 Button；导航离开时同时清除旧悬停选择，静止鼠标不会保留第二处高亮。原生 Button 处理确认键和点击，按钮类转发事件；不新增输入映射、全局输入处理器或 Tick。重复构建保持单次绑定，销毁时解除内部点击订阅。

本环节只实现 C++ 按钮类。现有 WBP 资产由团队手动更换父类和配置，五项菜单业务绑定适配是后续环节；本轮不代理创建、改父类或保存 Widget Blueprint。

验证状态：UE 5.8.3 Editor 构建通过，按钮专项 3 项和既有 UI／输入提示 20 项自动化通过，0 测试警告／失败。实际手工 WBP 仍待接入新父类，PIE、真实手柄观感和正式菜单五项功能接入未在本轮验收。

<a id="practice-menu-buttons-20261213"></a>

## 13. 练习菜单通用按钮接入（2026-12-13）

团队已手动将 `WBP_GF_MenuButton` 派生自 `HALMenuButtonWidget`，并在菜单中放置五个实例。本环节经用户授权，通过 Editor 接口迁移已有未提交的 `WBP_GF_PracticeMenu` 交互连接。该资产仍派生普通 `UserWidget`，第 11 节的两个函数签名和四个无参数请求分发器保持；`WBP_GF_Room` 的原绑定及业务调用链保持。

| 功能 | 旧入口 → 新入口 | 对外行为／条件 |
|---|---|---|
| 开赛 | `StartMatchButton` → `BTN_StartMatch.OnClicked` | `OnStartMatchRequested`；按 `bCanStart` 启用，非房主收起 |
| 继续 | `ResumeButton` → `BTN_Resume.OnClicked` | `OnResumeRequested`；按 `bCanResume` 启用 |
| 驾驶方式 | 自动加入 `DrivingModeButton` → 现有 `BTN_PadSettings.OnClicked` | C++ `ToggleDrivingOption`；保留本地偏好与原阶段锁定 |
| 重新选车 | `ChangeVehicleButton` → `BTN_ChangeVehicle.OnClicked` | `OnChangeVehicleRequested`；按 `bCanCancel` 启用 |
| 离房 | `LeaveButton` → `BTN_LeaveRoom.OnClicked` | `OnLeaveRequested`；按 `bCanLeave` 启用 |

蓝图保存变化限定为：五个新实例的 `Is Variable` 从 false 改为 true；四个点击入口切换到新组件；`ApplyView` 的四项启用目标和房主显隐目标改为新组件；`GetDefaultFocusTarget` 从旧 `ResumeButton` 改为 `BTN_Resume.GetFocusTarget()`，返回内部 `BTN_ClickArea`。字体、素材、Tint、内容和布局保持作者配置，未修改或保存按钮 WBP、Room 或其他资产。

Room 的驾驶方式适配优先使用新组件，动态刷新其标签和启用状态；重复初始化不会叠加订阅，销毁时解除绑定。存在新 `BTN_PadSettings` 时，保留的旧按钮和旧返回提示在运行时禁用并收起，Designer 中仍保留，团队可删除。仅旧布局继续使用原自动插入路径。菜单焦点 API 同时接受新按钮组件并解析内部焦点目标；按钮原有焦点／悬停／禁用表现继续由事件更新，没有新增 Tick 或输入映射。

验证状态：UE 5.8.3 Editor 构建通过；菜单 2 项、通用按钮 3 项、输入提示 7 项、UI 集成 13 项及驾驶方向 1 项，共 26 项自动化通过，0 测试警告／失败。检查涵盖正式菜单四分发器、房主显隐、禁用、内部默认焦点、驾驶方式绑定和内存中移除旧控件后的适配；菜单、按钮与 Room 蓝图均编译通过。布局与美术配置对比一致，菜单图表不再引用四个旧按钮；177 份受保护文件中仅菜单因迁移改变，测试期间全部保持。真实鼠标／键盘／手柄整条业务流程、双端开赛／重新选车／离房、正式比赛驾驶方式锁定和打包尚未在本轮实测。

2026-12-14 复核：上述接口与驾驶方式适配仍完整，跳过重复实现。当前开赛按钮在房主视图显示、非房主视图折叠，启用条件仍为 `bCanStart`；原生请求及服务器保留身份、阶段和就绪检查。菜单／按钮及房间开赛权限 7 项回归通过，0 测试警告／失败；三个相关蓝图状态正常，177 份受保护文件未变。本轮未修改源码或资产、未重新编译 C++，真实双端画面与完整开赛转场仍待实测。

<a id="practice-menu-match-20261214"></a>

## 14. 练习与正式比赛菜单显示（2026-12-14）

现有菜单继续共用按钮组件和原有对外接口，由 C++ 根据房间阶段更新显示。开赛入口仅在房间可用、`Phase=Open` 且本地玩家为房主时显示，启用仍取决于 `bCanStart`；进入比赛流程后统一折叠。

| 控件 | 练习阶段 | 比赛中（Playing） |
|---|---|---|
| `BTN_StartMatch` | 仅房主显示，按原条件启用 | 所有玩家均折叠，不能激活或导航 |
| `BTN_Resume` | `練習に戻る` | `試合に戻る` |
| `TXT_RoomType` | `PRACTICE ROOM` | `IN MATCH` |

返回练习时恢复对应文案和房主开赛入口；菜单重复打开及重新创建均应用当前阶段。保持原点击、返回、内部焦点和驾驶方式锁定，更新由现有阶段通知驱动，无新增 Tick。字体、图标、素材和布局保持作者配置，本环节不修改蓝图资产。

验证状态：UE 5.8.3 Editor 编译通过，新增阶段显示专项与既有菜单、按钮、输入提示、UI 集成及驾驶方向共 27 项回归通过，0 测试警告／失败。检查包含双方阶段显示、重复打开、菜单重建、返回练习恢复、继续分发器与布局保持；测试期间 182 份受保护文件未变。最终两端画面与按钮操作由用户手动验收。
