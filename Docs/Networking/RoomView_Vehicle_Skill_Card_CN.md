# 选车 UI 速查 · 从房间引脚接到主技能卡

**改选车页，打开 `WBP_GF_VehicleSelection → ApplyView`。** 房间根控件 `WBP_GF_Room` 已把最新的 `HALRoom View` 传到这里。画车辆列表用 `Vehicles`，查当前车型用 `Selected Vehicle Id`，按钮是否可点直接接对应的 `Can…`。现有 3D 预览也用这个 ID 调用 `BP_VehiclePreview → SetPreviewVehicle`。

## 截图里的引脚

左侧输入 `HALRoom View` 是**当前本地玩家**看到的一份只读房间快照。右侧各引脚可这样接到 UI。 [视图定义](../../Source/HAL_Future_Creation/HALFrontEndViewTypes.h) · [取值逻辑](../../Source/HAL_Future_Creation/HALRoomWidgetInterface.cpp)

| 引脚 | 含义与用法 |
|---|---|
| `Room Available`、`Catalog Loaded` | 房间组件和本地玩家数据已就绪、车辆目录已载入。目录就绪时可以画列表，图片仍可异步加载。 |
| `Menu Visible`、`Host`、`Request Pending` | 本地菜单是否打开、自己是否为房主、上次房间请求是否还在等服务器回复。 |
| `Can Select`、`Can Confirm`、`Can Cancel` | 分别接上一辆／下一辆、确认选车、撤回确认并重新选车的按钮。 |
| `Can Start`、`Can Resume`、`Can Return To Room`、`Can Leave` | 分别控制房主开赛、本地收起菜单继续驾驶、房主带全员返房、本人离房。 |
| `Phase`、`Local Phase` | 整个房间的阶段（选车开放、加载、倒数、比赛、结算等），以及本人的阶段（选车中、正在生成车辆、已就绪等）。 |
| `Local Number`、`Local Color` | 本人的 P1～P4 编号和标识色。编号 0 表示尚未分配。 |
| `Selected Vehicle Id`、`Selected Vehicle Name`、`Description` | 服务器已接受的本地选车 ID（如 `Car_03`）、显示标题、说明文字。选车时读车型文案，加载或结算时文字可随页面变化。 |
| `Loaded Preview`、`Status` | 已载入的静态预览图，优先 `PreviewImage`，再用车辆 `Icon`，两者都空时可显示占位图。`Status` 放操作提示、等待或拒绝原因。 |
| `Minimum Players`、`Loaded Players`、`Expected Players`、`Round Id` | 开赛最低人数、本局已回报加载完成的人数、应回报人数、本局编号。加载页用“已加载／应加载”。 |
| `Countdown Remaining`、`Match Remaining`、`Results Remaining` | 分别为开赛倒数、比赛剩余、结算后自动返房的剩余秒数，均按服务器时间计算。 |
| `Match`、`Show Results`、`Result Summary` | `Match` 可继续拆出每位参赛者的 HP、淘汰和胜者信息。`Show Results` 控制结算页显隐，`Result Summary` 可直接接结算文本。 |
| `Spectating`、`Can Cycle Spectator`、`Spectated Number` | 自己是否在观战、能否切换目标、正在看的玩家 P 编号。0 表示当前无目标车辆。 |
| `Seats`、`Vehicles` | `Seats` 是四个玩家座位，供参与者列表使用。`Vehicles` 是可选车型的展示条目，含 ID、车名、车辆简介、车辆图标和静态预览图。 |

## 维护选车目录和旋转预览

开发房间和展览房间共用 `/Game/Data/Gameflow/DA_VehicleCatalog_Default`。正式目录有 `Car_03` 至 `Car_12` 共十辆车。Car01、Car02 保留测试资源，正式房间不接受这两个 ID。

新玩家入房时，服务器预选 `Vehicles` 的第一项，当前为 Car03。要换默认车，把目标行移到数组首位即可。左右按钮按数组顺序循环。预选后仍为选车中，玩家确认后才会通过对应的 `VehicleClass` 生成练习车辆。取消确认或赛后返房时保留上次选择。

页码和下方斜条都按目录数量显示。`VehicleIndicatorRow` 现有 12 个位置，房间界面会收起多余的格子。如果今后超过 12 辆，需同步扩充该行和对应的高亮逻辑。

| 位置 | 以 Car03 为例 |
|---|---|
| `DA_VehicleCatalog_Default → Vehicles` | ID 填 `Car_03`，显示名填 `Car03`，车辆类选 `BP_VehiclePawn_Car_03`，`Icon` 选 `T_Car_03_Icon`。当前条目的 `Description` 和 `PreviewImage` 均留空，静态预览回退到车图。 |
| `BP_VehiclePreview → Class Defaults → Vehicle Mesh Map` | 键同样填 `Car_03`，值选车辆 Definition 的 `Presentation → Mesh`，此车为 `SKM_Car_03`。编译并保存预览蓝图。缺少键时，选车标题仍会切换，旋转模型会被隐藏。 |

新增车辆后，可在 Editor 控制台运行以下命令，向正式目录补录缺失的 HUD 主色。自动化 `HAL.FutureCreation.GameFlow.GF2.ConfiguredCatalogAssets` 会实际调用旋转预览，检查显示的模型与驾驶车型一致。

```text
RunCommandlet HALBuildVehicleHUDStyleCommandlet -Catalog=/Game/Data/Gameflow/DA_VehicleCatalog_Default.DA_VehicleCatalog_Default -FillMissingColors -WriteAssets
```

<a id="vehicle-selection-stage"></a>

### 调整选车页的出场灯光

选车页左侧的所有车型共用 `/Game/UI/GameFlow/Screens/PreMatchFlow/Preview/` 下的摄影棚和 UI 材质。车辆确认后进入练习，不会把展示灯带到场地。新车沿用原有的旋转预览即可。

| 想调整的效果 | 在哪里调 |
|---|---|
| 车身亮度、轮胎与前脸的细节 | `BP_VehiclePreview` 的 `PreviewLight` 是主灯，`StageFill` 补暗部。先调补光，再用浅色车检查主灯高光。 |
| 车漆和金属的彩色反光 | 在同一蓝图里调 `StageCyan` 和 `StagePink`。灯跟随摄影棚根节点，车辆旋转时灯位保持不动。 |
| 两侧可见光柱 | `M_UI_VehiclePreview` 的 `StageLeftColor`、`StageRightColor` 控制左右颜色，`StageBeamStrength` 控制整体亮度。换色时一起调整蓝图的轮廓灯。 |
| 切车亮起、待机摆动 | `StageBurst` 调切车时额外增亮的幅度，`StageSway` 调左右摆幅。分别设为 0 可关闭对应效果。 |
| 大车挡住灯位 | `StageMaxHalfLengthCm` 是保持原展示比例的车身半长上限，默认 254 cm。超过时，灯位向外移，车辆预览围绕轮胎接地高度等比缩小。实际车辆尺寸、碰撞和驾驶镜头不受影响。 |

房间控件向 `VehiclePreviewImage` 的本地动态材质提供 `StageStartSeconds` 和 `StageHalfLengthCm`，这两个值由程序维护。未选车时灯柱隐藏。确认观感时，建议从 Car04 切到 Car05，等车身转到侧面，检查长车留白和普通车型的轮胎阴影。

<a id="vehicle-portrait-clarity"></a>

### 选车图与旋转模型的清晰度

正式选车页中央的旋转模型来自 `BP_VehiclePreview` 的场景捕获。原生静态选车视图使用目录里的 `PreviewImage`，留空时显示 `Icon`。两者都能显示同一辆车，清晰度要分别验收。

| 车型 | 在同机位复拍时查到的原因 |
|---|---|
| Car03、04、05、06、08、11 | 原拍摄时，`T_Decals` 或 `T_Decals_2` 的 2048 × 2048 图集仅载入 64 × 64。单独载入完整贴花即可还原 Car06 的 `POLICE`、引擎盖 `72` 和 Car04 的 `04`。 |
| Car07、09、10、12 | 这四辆使用的 `T_Decals_3` 或 `_4` 当时已经是完整的 2560 × 2560。共用车身纹理 `Textures1`、轮胎颜色和轮胎法线在原拍摄中仅载入 64 × 64，完整尺寸均为 1024 × 1024。 |

**静态图。** 复拍时只给离屏拍摄进程加 `-NoTextureStreaming`，载入车辆材质并预拍一帧，用 `ListTextures -CSV` 核对实载尺寸后，按原机位输出 1254 × 1254。十张 PNG 已重新导入原有同名纹理。另开 UE 进程从正式资产导出，十张 RGBA 与复拍源图逐像素一致。Car01、02 的纹理包 SHA-256 与替换前一致。[车门和车号的原尺寸对照](../Presentation/Images/VehiclePortrait_Decal_Comparison.png)

**旋转模型。** 在 `DA_VehicleCatalog_Default → Vehicles → Display → Preview` 勾选 `Full Detail Selection Preview`。正式目录的十辆车均已开启。离屏摄影棚远离玩家相机，默认流送曾让 Car06 的 2048 × 2048 贴花在旋转时只载入 64 × 64。房间更新所选车型后，只为当前预览网格申请完整贴图。切换到未开启此选项的车型、确认进入练习或关闭房间时，UE 恢复按距离管理该组件。

**实测。** 2026-11-26 在 UE 5.8.3、D3D12、默认纹理流送下进入 `MVPB_PracticeRoom`，用正式选车按钮轮选 12 辆车。每辆车都正常旋转。Car03–12 的 43 组车型与材质贴图组合实载尺寸均达到纹理上限。再次从 Car12 切到 Car01、02，再选 Car03 确认进入练习，预览的流送开关均按预期切换。目录与房间 UI 自动化共 14 项通过。[选车界面实拍](../Presentation/Images/VehiclePortrait_Selection_Verified.png)

Editor 通过工程统一入口 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 增量构建。另编译独立 Win64 Development Game，确认选车逻辑可以在游戏目标链接。上述画面取自 Editor 的 PIE。独立目标的完整构建命令如下。

```powershell
& 'D:/Program Files/Epic Games/UE_5.8/Engine/Build/BatchFiles/Build.bat' HAL_Future_Creation Win64 Development '-Project=D:/HAL_Future_Creation/HAL_Future_Creation.uproject' -WaitMutex -NoHotReload -NoLiveCoding '-Log=D:/HAL_Future_Creation/Saved/VehiclePortraitClarity/Release/GameUBT.log'
```

## 编辑选车技能说明

打开 `/Game/Data/Gameflow/DA_VehicleCatalog_Default`，展开 `Vehicles`，按 `Vehicle Id` 找到车型，在 `Display → Skill → Primary Skill Description` 填写玩家能读懂的一到两句短日语。Car01 和 Car11 各有独立条目，即使技能同名也可以分别改文案。[目录结构](../../Source/HAL_Future_Creation/HALVehicleCatalog.h)

| 字段 | 玩家在哪里看到 |
|---|---|
| `Primary Skill Name` | 选车主卡片的技能名称 |
| `Skill Icon` | 选车界面的技能图标 |
| `Primary Skill Description` | 选车主卡片上技能名下方的正文 |
| `Primary Skill Input Hint` | 选定车型后在练习房显示的补充操作提示 |

选车主卡片按本机选中的车型读取简介，正文自动换行。改完目录后，切换车型即可在技能名下核对新文案。技能的实际行为与调参由车型授予的技能及其配置决定。[车型与技能图标对照](../Presentation/Vehicle_Skill_Icons_CN.md)
