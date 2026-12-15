# 四種即時拾取道具

## 狀態與驗證界線（2026-12-01）

### 下課交接：重編後原生 22/22；雙端測試未通過，下一步先編譯遠端車輛查找修正

用戶於本輪再次完成統一入口編譯：`BuildAndLaunch_20261201_172152_241_2979bd`，UE5.8.2-56702186、Win64 Development Editor、exit0、10.66 秒／4 actions。DLL 時間晚於通知計數測試修正。重開 Editor 執行 `Automation RunTests HAL.FutureCreation.Pickups+HAL.FutureCreation.UltimateEnergy+HAL.FutureCreation.MovementAreas+HAL.FutureCreation.SpecialBallSupply`，實際 **22/22 通過**，包含重入測試。證據 `Saved/PickupSupply/EditorVerification_AfterRebuild_20261201.log`，已加入 JSON 的 `post_rebuild_native`；下方 21/22 為修正前歷史。

命令列 `UnrealEditor-Cmd.exe` 和 `UnrealEditor.exe` 啟動仍無測試報告，故改由 Editor 的 Standalone Game 啟動兩個獨立進程，在 `MVPB_NetTest`／17777 建立 Listen Server 與 Client，日誌確認成功 Join。兩組結果分開記錄：

- `HAL.NetworkSmoke.VehiclePickups`：主、客各 1 項均 timeout，沒有進入道具交易階段。已定位新測試以 `It->GetController()` 過濾遠端車輛；其他玩家 Controller 不複製到此客戶端，故永遠找不到 OtherASC。對照既有 ArenaGenerator／BlackHole／Camera 等測試，已將本測試改成 `It->GetPlayerState()`，只改測試來源、**尚未重編／複測**。原失敗不能視為已修好，正式玩法 C++ 未因本問題變更。完整留檔 `Saved/PickupSupply/Network_Vehicle_R1/Host.log`、`Client.log`。
- `HAL.NetworkSmoke.PickupSupply`：獨立雙端實跑成功進入 Playing，伺服器送出一件 Energy 道具，`HALPickupPad_0` 中心 `(310.03,-360.03,147.50)`；未觀察到第二次生成，根因尚未證實。用戶按 Esc 停止電腦操作，之後因下課要求暫停；**截至交接快照尚無該輪完成／通過報告，不得宣稱通過或確定是阻擋造成**。兩端快照保留於 `Saved/PickupSupply/Network_Supply_R1`，下次先讀取完整結束紀錄，再檢查第二點地面／佔位、週期及客戶端階段。

試跑只經 Editor 改暫存偏好，未改工程 Config：原先為 Selected Viewport／Standalone／1 人／RunUnderOneProcess=True／額外參數空白；**暫停時尚未恢復**，目前 Standalone Game／Listen Server／2 人／RunUnderOneProcess=False，AdditionalLaunchParameters 含 `Automation RunTests HAL.NetworkSmoke.PickupSupply` 與 `-TestExit="Automation Test Queue Empty"`。下次一般試車前先恢復或清空，避免按 Play 自動執行測試及退出。幾次 Python 嘗試未成功轉換未公開的設定 Enum，均在寫入前中止；最後用 UI 設定，字串參數以原生名稱讀寫。不得把這些設定腳本當作驗證。

下次入口：先核對 Git／實際引擎、是否還有本輪進程與未保存工作；取得用戶正常環境的統一編譯，把遠端查找修正編入 DLL；再跑 VehiclePickups 雙端與 PickupSupply 完整雙端，按證據處理第二件未生成原因，最後做正式圖駕車／畫面驗收並恢復試跑偏好。原生 22/22 是本次已通過結論；網路、四人、正式圖駕車、Game／Cook／效能仍未驗收。所有工作仍在 detached HEAD `f6dcf8c` 工作區，**未提交／Push，跨設備前需正常提交同步，不能只靠本機 Saved**。用戶要求下次繼續，今天不再啟動編譯／測試或操作 Editor。

### 最新接續：補給平台已落圖；22 項中 21 通過，通知計數測試修正待重編

本輪接續 detached HEAD `f6dcf8c` 與全部起始改動。本機 UE **5.8.2-56702186**，最新已成功建置為統一入口 `BuildAndLaunch_20261201_170201_535_30d450`（Editor 增量 exit0，6.43 秒／4 actions），包含前輪 fixture 初始化修正及補給平台程式。本輪透過正常 Unreal Editor UI 開啟工程執行自動化，沒有再出現前輪初始化崩潰。

- `Automation RunTests HAL.FutureCreation.Pickups` 的前綴同時匹配 `Pickups` 與 `PickupSupply`：11 項中 10 通過、1 失敗；道具 6/7、補給平台 4/4。
- 唯一失敗 `ReentrantOverlapCannotDoubleGrant` 預期屬性通知 1 次，實際 2 次。實際日誌為 HP **50 → 75 → 75**，重入拒絕、最終血量及消耗斷言均未失敗。既有 `UHALHealthAttributeSet::PostGameplayEffectExecute` 用 `SetCurrentHP` 再次校正，會觸發同值通知。已只修正測試：每個通知仍嘗試重入，另計 `OldValue != NewValue` 的真正資源變更並要求恰為 1 次，且要求至少收到一次通知。**修正後尚未重編／複測，不得寫為 7/7。**
- `Automation RunTests HAL.FutureCreation.UltimateEnergy+HAL.FutureCreation.MovementAreas+HAL.FutureCreation.SpecialBallSupply`：11/11 通過。兩輪合計 **21/22**，沒有本次全量測試結論。
- 本輪測試腳本啟動的 Editor-Cmd 仍未產生日誌及 `index.json`，入口明確以 Missing report 失敗；不以進程啟動或退出碼取代測試結果。

透過執行中的 Editor 執行 `Tools/CreatePickupSupplyAssets.py`，新建、編譯、保存 `/Game/Blueprints/Pickups/BP_PickupPad`，新建 `/Game/Data/Pickups/DA_Arena_PickupSupply`，並保存正式 `MVPB_Match` 的兩個新增 Actor。BP 只繼承原生平台，無新增玩法節點。平台共用既有特殊球平台模型及 500 cm 直徑／3 cm 厚度，保持無碰撞；原特殊球 DA、模型／材質及四份道具 BP 的磁碟 SHA-256 均保持。讀回設定與座標如下：

| 項目 | 保存／讀回結果 |
|---|---|
| 首次補給／之後間隔 | 15 秒／25 秒（全場一次，並非每台各一次） |
| 預告／阻擋寬限 | 1.5 秒／2 秒 |
| 道具池 | Healing、Energy、ImpactImmunity、Boost；每袋各一次，跨袋避免立刻重複 |
| 生成淨距 | 8 cm；球形底部離地，生成前檢查地面與佔位 |
| `PickupPad_NW` | `(-3058.738, 2923.811, -200.274)`，RotationOrder 0 |
| `PickupPad_SE` | `(2941.262, -2576.189, -200.274)`，RotationOrder 1 |
| 大綱目錄 | `Gimmick/Pickup Pads` |

規則由伺服器 GameState 的 `UHALPickupSupply` 定時驅動；平台輪替、預告後不偷換位置／種類、全部被擋時不消耗道具袋、未拾取道具佔位、離開 Playing 清理自身生成道具，均由本次 4 項原生測試覆蓋。獨立時鐘不改特殊球補給。表現沿用現有平台預告材質／音效，實際外觀及駕車拾取仍待驗收。

本輪關閉 Editor 後執行 `BuildAndLaunch.cmd -NoLaunch -NoPopup`，仍於引擎批次 Source 前置檢查 **exit999**，未進入修正版 C++；證據 `Saved/BuildTool/BuildAndLaunch_20261201_172048_639_eef052/Result.json`。未進行繞過存取限制、清快取、Live Coding 或替代編譯參數。下一步由正常終端執行同一入口，成功後重開 Editor 先重跑上述 22 項，再跑道具／平台主客雙端。**本輪未完成網路測試、PIE 駕車、四人、Game Target、Cook 或效能驗收；未提交／Push。**

可隨 Git 保存的詳細證據索引：[本輪驗證摘要](Pickup_Supply_Verification_20261201.json)。本機完整紀錄：`Saved/PickupSupply/EditorVerification_20261201.log`、`CreatedAssets.json`、`AfterAssets_Audit.json`。以下為歷史紀錄，以本節為最新現況。

### 最新接續：Editor 編譯已通過，四個 BP 已保存；測試初始化修正待重編

用戶透過統一入口完成 **UE 5.8.2 Win64 Development Editor 增量編譯，exit0，41.20 秒／8 actions**，並啟動 Editor。正式證據 `Saved/BuildTool/BuildAndLaunch_20261201_162655_412_915fdd/Result.json`。這次確實包含修正後的 Pickup 網路複製函式；不再停留於下方歷史的「未編譯」狀態。

已透過執行中的 Unreal Editor Python 建立、編譯、保存下表四個 BP，並再次執行腳本做只讀核對。`Saved/VehiclePickups/CreatedAssets.json` 包含四份讀回的種類／數值／模型／音效；檔案實際存在於 `Content/Blueprints/Pickups`。未新增 gameplay Blueprint 節點或修改／保存地圖。原始 1,748 個 Content 檔案基線在 `Saved/VehiclePickups/ExistingAssets_Before.json`，比對結果另存同目錄 `ExistingAssets_Audit.json`。

命令列 Editor-Cmd 兩次啟動雖回報 exit0，卻沒有預期日誌或產物，因此**不視為建立／測試證據**；改由 Editor UI 的 Output Log 執行 Python，畫面及專案日誌皆確認 `HAL_PICKUP_ASSETS_READY`。`Automation SetReportExportPath` 並非該版有效指令，沒有產出報告。後續實際執行 `Automation RunTests HAL.FutureCreation.Pickups`，引擎找到 7 項，但第一項 `BoostRefreshExpiryAndSkillIsolation` 因**測試 fixture 初始化次序**觸發 `VehicleConfigurationApplication.cpp:29` 的 `!HasActorBegunPlay()` 斷言並結束 Editor，**本輪自動化未通過**。詳見 `Saved/Logs/HAL_Future_Creation.log` 的 07:36:36–07:36:38 UTC；不是已證明的拾取玩法錯誤。

已修正 `FPickupWorld`：車在 Possess／DispatchBeginPlay 前明確呼叫 PreInitializeComponents／InitializeComponents／PostInitializeComponents，與現有能量區測試的 fixture 一致，避免後續 InitializeActorsForPlay 對已 BeginPlay 的車重新做 PreInitializeComponents。本次只改測試來源，**尚未把此修正重編進 DLL**；不能再用舊 DLL 重跑該 fixture。已請用戶再次執行統一入口，等待結果。下一入口：重編通過後先重跑 7 項 Pickups，再跑資源／MovementAreas 回歸、雙端和團隊實際駕車。四 BP 已可在 Content Browser 找到，但目前不得稱為玩法驗證完成。

以下為先前實作與編譯失敗的歷史記錄，現況以上述最新接續為準。

已加入 C++ 拾取 Actor、瞬間治療／獨立限時 GE、7 項原生測試、1 項雙端測試、BP 預設建立腳本和測試入口。**C++ 編譯尚未通過、未執行 Unreal 自動化／聯機／畫面驗收，四個 BP 資產尚未建立。** 本次工作區起點為 detached HEAD `f6dcf8c`（Energy field Ver.1），接續時工作區乾淨；未切分支、提交或 Push，未修改現有 BP／地圖／DA／配置。

### 同日手動編譯失敗與修正

用戶手動執行統一入口已進入真正 C++ 編譯，兩輪 `Saved/BuildTool/BuildAndLaunch_20261201_162114_169_ae5390`（130.50 秒）及 `BuildAndLaunch_20261201_162443_185_934e7b`（5.85 秒）均 **exit6**。實際錯誤為新 `HALVehiclePickup.cpp` 的 `GetLifetimeReplicatedProps` 形參命名 `Out`，而 `DOREPLIFETIME` 巨集使用固定名稱 `OutLifetimeProps`，導致三條 C2065。已在 .h／.cpp 統一改名，並更新 Super 呼叫；日誌未發現其他編譯錯誤，但不能據此聲稱連結成功。修正後代理再次嘗試統一入口，仍受本環境限制於 Source 前置檢查 **exit999**（`BuildAndLaunch_20261201_162539_972_814fa6`），未進入修正版 C++ 編譯。`git diff --check` 通過；等待正常環境以同一入口重編。以下「未進入編譯」記錄指代理環境的先前嘗試，不能用來描述這兩輪用戶手動編譯。

本機引擎檔案 `D:\Unreal Shit\UE_5.8\Engine\Build\Build.version` 實際為 **5.8.2-56702186**，不是狀態文件中其他設備的 5.8.3。編譯未進入 UHT／C++，沒有本次通過證據：

- 統一入口 `BuildAndLaunch.cmd -NoLaunch -NoPopup`：預設沙箱 TEMP 無法建立引擎批次鎖，停留在等待訊息；已透過該工具會話 Ctrl+C 結束本次啟動。
- 同一入口、僅把當次行程 TEMP／TMP 設為允許的 `C:\Users\USER\AppData\Local\Temp`：引擎 Build.bat 的 Source 前置檢查 **exit 999**。日誌 `Saved/BuildTool/BuildAndLaunch_20261201_155239_638_1dfc07`。
- 為診斷批次檔問題，例外直接呼叫 UBT，維持相同 Editor Target、Win64、Development、`-WaitMutex -NoHotReload -NoLiveCoding`；結果為 **UnauthorizedAccessException：無法進入 Engine/Source，exit 1**。確認是環境存取限制，沒有進一步改寫引擎、清快取或變更權限。使用者目前也無法代為編譯。

UBT 診斷完整命令（工作目錄 `D:\Unreal Shit\UE_5.8\Engine\Source`，非新的日常建置入口）：

```powershell
& 'D:\Unreal Shit\UE_5.8\Engine\Binaries\ThirdParty\DotNet\10.0\win-x64\dotnet.exe' 'D:\Unreal Shit\UE_5.8\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll' HAL_Future_CreationEditor Win64 Development '-Project=D:\Unreal Shit\HAL_Future_Creation\HAL_Future_Creation.uproject' -WaitMutex -NoHotReload -NoLiveCoding '-Log=D:\Unreal Shit\HAL_Future_Creation\Saved\Pickup_UBT_Diagnostic_20261201.log'
```

完成的靜態檢查：`git diff --check`、BP 建立腳本 Python AST、測試入口 PowerShell AST；對照本機 GameplayEffect.h 確認 `SetDuration(float,bool)` 和 `FGameplayEffectQuery::EffectDefinition` 存在。這些不能代替編譯、BP 編譯或遊戲驗證。

## 補給投放（2026-12-11 起）

`UHALPickupSupply`（比賽 GameState 上的伺服器元件）負責投放，不再使用固定發射點；`AHALPickupPad` 已退役，只保留讓舊地圖能載入，遊戲中不顯示。

- **時間**：首次落地在進入 Playing 後 `FirstDropSeconds`，之後每 `DropInterval` 一次（落地到落地）；道具在落地前 `FlightSeconds` 擲出。道具袋與不重複規則不變。
- **落點**：每次取樣 `CandidateCount` 個點，一半在場地內均勻分佈，一半在隨機玩家周圍 `CrowdRadius` 內。有效落點必須是接近場地地板高度的平坦靜態地面、在場邊 `EdgeMargin` 以內、距每輛存活車至少 `MinVehicleDistance`，且不與實體阻擋、未拾取道具（包括飛行中的）或球的範圍重疊。每個有效點的擁擠度是周圍玩家各自依距離遞減的貢獻總和；抽選權重為 `lerp(1, (擁擠度/最高擁擠度)², CrowdBias)`。全部無效時在 `BlockedGrace` 內每 0.25 秒重試，仍失敗就跳過本輪、不消耗道具袋。
- **場地範圍**：取自 `HAL Match Ball` 對該地圖登記的中心與可玩半徑。未登記的地圖只有列在 `HAL Pickup Supply → ExtraMaps` 才會投放。從比賽圖複製來的地圖要在 `ArenaOf` 填那張比賽圖，就會沿用它的場地範圍，從真正的場邊外拋入；`ArenaOf` 留空時沒有場邊可依據，改以玩家中心為圓心、`FallbackSearchRadius` 為半徑找落點，並從這個圓外拋出，在大場地上起點可能仍在場內。`ExtraMaps` 的地圖可開啟 `bDropNearPlayers`：落點只在玩家周圍 `NearPlayersRadius` 內找（仍與每台車保持 `MinVehicleDistance`，人多處依然較易被選），場上沒有玩家時才退回整個場地；`PickupTest` 開啟此項、半徑 15 m，讓道具每次都掉在車子附近。
- **飛行**：起點在場地中心指向落點方向、場邊外 `LaunchOutside`、地板上 `LaunchHeight`，左右隨機偏 `LaunchSpread`。`ExtraMaps` 的地圖可開啟 `bFixedEntrySide`，改為一律從 `EntrySideYaw` 指定的世界方向進場（0 = +X，即畫面上方）。道具 Actor 一生成就在落點上（`FHALPickupDelivery` 複製起點、開始時間、秒數與弧高），只有表現沿拋物線移動：水平等速、中點比直線高 `ArcHeight`。各端依同步的伺服器時間計算位置；道具只在飛行中開啟 Tick，落地即關閉。
- **落點提示**：飛行期間地面圈在落點閃爍，從 `LandingRingStartScale` 倍收縮到實際拾取半徑；同時播放 `SupplyIncoming` 音效。
- **飛行拖尾**：飛行中的球後方拖出一條由球往後收細、淡出的光帶（`Pickup Projection → FlightTrail`），顏色與該道具的投影色相同；落地或隱藏時停止產生，已畫出的一段在原處淡出。拖尾只是本機表現，不複製、不影響拾取。
- **拾取時機**：飛行中拾取範圍關閉碰撞、`TryCollect` 一律拒絕；伺服器計時落地後才開放並立即檢查範圍內的車。回合結束時，補給生成的道具（含飛行中）一併清除。

## 規則與責任

`AHALVehiclePickup` 是四種道具共用的 C++ Actor，`Settings.Kind` 決定效果，BP 只設定外觀、音效和數值。道具沒有 ASC、背包或重生機制，也沒有 gameplay Tick。

| 種類 | 預設效果 | 結算入口 |
|---|---|---|
| Healing | 立即 +25 HP，限制在 MaxHP | Instant `UHALPickupHealingEffect`，由既有 Health AttributeSet clamp |
| Energy | 立即 +25 技能能量，容量 100 | 既有 `GrantUltimateEnergy()`，先結清自然回能、更新技能就緒 |
| ImpactImmunity | 防衝撞 8 秒 | `UHALPickupImpactImmunityEffect`，獨立於技能 GE |
| Boost | 5 秒；加速度 ×1.5、駕駛速度上限 ×1.25 | `UHALPickupBoostEffect` → Movement AttributeSet → 既有 Movement Bridge |

防衝撞沿用 `State.Combat.ImpactImmune`：免除規則追加的撞擊／脫球，不免傷，不取消自然 Chaos 接觸、推動或球／機關的傷害。

同種限時道具採 AggregateByTarget、最多一層；重吃更新該道具的參數並重新計算配置秒數，不累加時間或強度。不同強度／秒數的道具以最新成功拾取的配置為準。技能和道具使用不同 GE 定義，彼此的持續時間和移除分開；移動倍率仍沿用 `clamp(1 + 所有加成 delta, 0, 3)` 的既有規則。

## 拾取流程

- Sphere 為 QueryOnly，只對 PhysicsBody／Pawn 產生 Overlap；不擋車、不模擬物理。只接受 `ATestVehiclePawn` 的根底盤，不接受球、技能、裝飾模型或其他 Actor。
- 伺服器檢查實際底盤 Overlap、有效配置、目前 Avatar／Controller、已初始化 GAS、存活、世界互動與玩家恢復權限；不使用本機玩家索引或客戶端上報的目標。
- 同步 transaction guard 防止 GAS 屬性通知重入；效果成功（實際增加資源、資源已滿而無可增加，或套用限時 GE）後，才將道具標為已消耗。瞬間 GE 不以 ActiveEffectHandle 是否有效判斷成功，改讀真正 HP 增量。
- 滿 HP／能量時仍會拾取並消耗道具，收據的實際增量為 0，資源不變（2026-12-04 依實玩回饋修改：碰到卻不消失會被誤認為故障）。能量系統尚未初始化或計時未啟動時仍拒絕。車仍停在範圍內但因階段／初始化未通過時，以 0.1 秒 Timer 重試；Timer 只在有底盤候選但尚未成功時運作，離開、消耗或銷毀即清除。
- 多候選同步掃描按 PlayerId、Actor ID 排序。先到達且完成合法伺服器 transaction 的車獲得道具；不承諾按客戶端各自看到的進入時間仲裁。
- 成功後立即關閉拾取、隱藏模型與標籤，保留 Actor 1 秒讓複製的收據抵達各端，再由伺服器銷毀。收據只含領取車和實際增量／持續秒數，沒有持有或停止車上 GE 的責任。
- 限時 GE 標記為 Avatar scope，沿用既有 Avatar 清理。道具銷毀不終止已取得的效果。

## 編譯後建立四個 BP

1. 在可正常建置的環境，關閉 Editor／Live Coding，從根目錄執行 `BuildAndLaunch.cmd -NoLaunch -NoPopup`。首次新增反射類別需要完整 Editor Target 增量編譯，不能只用舊 DLL 或 Live Coding。
2. 編譯通過後開啟 Editor，使用 **Tools → Execute Python Script** 執行 `Tools/CreateVehiclePickupAssets.py`。若該介面未啟用，先在編輯器啟用 Python Editor Script Plugin／Editor Scripting Utilities 後重開；本次未變更工程插件設定。
3. 腳本透過 Editor 建立、編譯、保存下表四個新 BP，無 gameplay Event Graph 接線、無地圖變更。既有同名資產先只讀核對；沒有本腳本標記或配置不同則中止，不覆蓋。腳本與 BP 編譯／讀回仍待實跑，不能把預定清單當作已建立資產。

| 預定資產（均在 `/Game/Blueprints/Pickups`） | 模型佔位 | 新 BP 預設 |
|---|---|---|
| `BP_Pickup_Healing` | Engine Sphere，Scale 0.7 | Healing、Amount 25；HealingReceived 音效 |
| `BP_Pickup_Energy` | Engine Cube，Scale 0.7 | Energy、Amount 25；SupplyIncoming 音效 |
| `BP_Pickup_ImpactImmunity` | Engine Cylinder，Scale 0.7 | ImpactImmunity、8 秒；SupplyIncoming 音效 |
| `BP_Pickup_Boost` | Engine Cone，Scale 0.7 | Boost、5 秒、1.5／1.25；BoostStart 音效 |

所有新 BP 的拾取半徑為 350 世界 cm（2026-12-11 由 140 放大，與特殊球底座同尺寸；BP 未覆寫，跟隨原生預設），Amount 25、加速度 1.5、上限 1.25；未使用的種類欄位不參與結算。僅設定新 BP 的 Settings、PickupVisual 模型／縮放與 PickupSound；PickupFX 留空，供後續美術配置。成功後會產生 `Saved/VehiclePickups/CreatedAssets.json`；尚未產生該報告。

將四個 BP 拖到關卡，**Actor 原點放在行車地面上**（2026-12-11 起；範圍是以原點為中心的球，地面圈外緣即實際拾取範圍），底盤碰到範圍即可使用。調整 **Pickup → Settings**，選中 Actor 可看到原生 Sphere 的彩色範圍；遊戲中勾 **Pickup → Debug → Debug Draw** 可顯示球形與實際領取數字。半徑不隨 Actor Scale 變化，外觀尺寸請調 PickupVisual 元件。`hal.PickupLog 1` 開啟伺服器成功交易日誌，預設關閉。`ReceiveCollected` 只供輕量 UI／特效連接，不得在 BP 再修改 HP、能量或移動規則。

## 待執行驗證

編譯與資產建立成功後：

```powershell
.\Tools\TestVehiclePickups.ps1 -EngineRoot 'D:\Unreal Shit\UE_5.8'
```

測試入口會要求新 DLL 包含至少 **7 項 Pickups 原生測試**，並執行既有 UltimateEnergy／MovementAreas 回歸；通過後才開兩個獨立 NetTest 進程執行 **HAL.NetworkSmoke.VehiclePickups**（主客各 1 項、80 ms 主機出站延遲）。只執行原生可加 `-SkipNetwork`。這些測試目前都**未執行**。

7 項原生覆蓋：非法配置、瞬補上限／實際增量／重複消耗、滿資源仍消耗且收據為 0／結算後／死亡／遠距拒絕、回能交易、加速刷新與技能獨立到期、防衝撞獨立來源與 Avatar 清理、同步 HP 通知重入。雙端用真底盤 Overlap 給主客各四種道具，檢查客戶端無結算權、重複搶同一道具被拒絕、HP／擁有者能量／雙方 Tag 複製、到期與 Actor 銷毀。

團隊畫面驗收另需：四種 BP 的模型／標籤與音效；低速、高速、側向、跳躍擦邊拾取；兩車同時搶；滿資源時拾取（道具消失、資源不變）；帶球吃防衝撞後受擊仍扣血且不因規則脫球；加速期間經過打滑／減速區；效果結束後手感恢復；道具消失後效果繼續；換車／回房不殘留。正式四人同屏、Game Target、Cook、效能皆未驗證。
