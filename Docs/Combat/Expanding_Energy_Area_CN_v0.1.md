# 擴散式回能區域

2026-11-27；接續 `main/516a52d`。實際本機引擎 **UE 5.8.2 / CL 56702186**。

**狀態：C++、測試與執行腳本已撰寫，尚未編譯或實測通過。** 統一構建入口在引擎 Source 前置檢查失敗，沒有進入 C++／UHT／連結；舊治療區、自然回能和團隊其他引擎版本的結果不能替代本次驗證。詳見[本輪記錄](Expanding_Energy_Area_Verification_20261127.json)。

## 行為與數值

獨立 Actor `AHALExpandingEnergyArea`，沿用治療區的世界 XY 圓柱判定與擴張形狀。伺服器每 0.02 遊戲秒取樣車輛中心，生成時先取樣一次，擴張期間即能進入；生成者也受益。角色須存活、配置有效、已綁定 ASC 並有可用的大招資源／主技能。

| 設定 | 預設 | 說明 |
|---|---:|---|
| Expansion Seconds | 2 s | 1 cm 種子半徑線性擴大；0 為立即全範圍 |
| Duration Seconds | 5 s | 擴張完成後的維持時間；總壽命 7 s |
| Maximum Radius | 500 cm | 世界半徑，不隨 Actor Scale／Rotation 變化 |
| Half Height | 200 cm | Actor 中心上下各 200 cm |
| Energy → Energy Per Tick | 10 點 | 每期額外增加的大招能量；可調 0.01～100 |
| Energy → Period Seconds | 1 s | 完整週期後才補能；可調 0.1～60 |
| Debug Draw | false | 遊戲中青色擴張／黃色維持範圍，並顯示實際入帳文字 |
| Show Editor Gizmo | true | 選取物件時畫黃色最大半徑圓與青色高度圓柱 |

進區不立即補能，離開最後來源後停止額外補能；已增加的點數保留，**原本自然回能繼續執行**。多區取最高 `EnergyPerTick / PeriodSeconds`，同速率取較短週期，不相加。同配方來源切換／重複登記保持原有週期；不同配方切換會重新等待完整一期。

區域從 BeginPlay 開始計時，不另外等待正式比賽開始；可以先放在測試場，但建議將維持時間調長，避免開場即到期。瞬時補能是否允許仍由既有資源系統決定：倒數、結算、失去有效駕駛者、淘汰等情況不因進入區域而繞過限制。

## 與既有能量系統的接法

`UHALEnergyAreaReceiver` 隨原生車輛建立，接到既有 ASC 綁定／解除、離場、死亡流程。它聚合來源、維持一份 `UHALEnergyAreaEffect`，並以單一伺服器 Timer 呼叫 `UHALAbilitySystemComponent::GrantUltimateEnergy`。

這個 GE 是 Infinite、Avatar Scope 的**區域狀態標記**，不是直接改 Energy 的 Periodic Modifier。原因是既有大招能量會按時間結算自然回能，還要更新技能就緒、伺服器時間戳和 Owner 複製；直接加 Attribute 會繞過這些流程。補能統一使用既有交易入口，沒有新增另一份能量，也沒有修改自然回能、Fever 倍率或技能消耗規則。

- 每次先結清自然回能，再由交易回傳區域實際接受點數；容量沿用 `HALUltimate::Capacity = 100`。
- 自然回能受既有 Fever 自然回能倍率影響；區域每期的 10 點是獨立固定加點。
- 滿能量仍可留在區域／保留週期，之後施放技能耗能可在下一期補回；接受量為 0 時不顯示補能文字。
- 死亡同步清空來源、Timer 和自己持有的 GE；離場、換 Avatar 和 Owner／區域銷毀沿用相同清理界線。
- 只移除自己保存的 GE Handle，不清除治療區、自然回能或其他技能的效果。
- 無 Gameplay Ability、無核心 Tick；Actor Tick 僅沿用可關閉的範圍除錯顯示。

新增 Tag：`State.Energy.Area` 和 `Effect.Vehicle.EnergyArea`。不改動現有 `GrantUltimateEnergy` 實作。治療區與回能區可同時存在，兩者的接收元件、來源、Timer 和狀態 GE 各自獨立。

## 顯示與網路

設定和開始時間由區域複製，客戶端依伺服器時鐘顯示目前半徑；客戶端不計時補能、不接受任意輸入點數。資源仍由既有 Owner-only 能量 Attribute 複製給玩家，沒有誤把遠端玩家的私人能量當作本機可讀資料。

若目前來源中有開啟 Debug Draw 的回能區，額外補能入帳後選一個區域發一次 Unreliable NetMulticast，顯示黃色 `+10.00 Energy (目前 / 100.00)`，車輛中心上方 180 cm、0.8 秒。自然回能、滿能量／被拒絕交易不發字；接近滿能量時顯示實際接受量。多區重疊只發一份。這是開發除錯資料，Shipping 不發送／不繪製，可因封包遺失略過，不作可靠紀錄。

Editor Gizmo 重用既有原生 `UHALHealingAreaGizmoComponent` 錨點與 Visualizer，保留類別名稱以維持既有治療 BP 相容性；Visualizer 依 Owner 分別讀治療／回能設定，治療綠色、回能黃色。錨點仍是 Editor-only、無碰撞／物理／複製／Tick，沒有加入新模組或插件。沒有製作正式美術／Niagara 或能量飄字 UI。

## 建立 BP 與擺放

1. 保存關閉 Editor／Live Coding，先用工程根目錄 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 編譯。
2. 重開 Editor；Content Browser → Blueprint Class → All Classes → `HALExpandingEnergyArea`，建立例如 `BP_ExpandingEnergyArea`。
3. Class Defaults → Energy Area 調整上表參數，先勾 Debug Draw，維持時間可先設 60 s，Compile／Save。
4. 拖進測試場，Actor 中心高度要讓圓柱上下界包住車輛中心；範圍改 Maximum Radius，不用 Scale。Editor 最大範圍預覽與遊戲中目前半徑的貼地網格是兩件事。
5. 進遊戲先施放技能耗掉一些能量，再駛入；觀察「自然回能＋每期額外 10 點」，駛出後只剩自然回能，滿 100 不再顯示補能字。

動態調試：Project Settings → Game → HAL Debug → Energy Area，將 Default Energy Area Class 設為上述 BP（原生類也能直接使用），Forward Distance 預設 350 cm。遊戲控制台輸入 **`HALSpawnEnergyArea`**。類別／距離由伺服器選取，保留 BP 自己的預設；空類、非法數值或沒有有效車輛時拒絕生成。原生類 Debug Draw 預設關閉。Shipping 禁用調試指令。`hal.EnergyAreaLog 1` 可查看每次 Requested／Accepted 點數。

本輪只實作獨立區域，尚未加入柱子隨機池或比賽生成節奏。代理沒有建立／編輯 BP 或地圖。

## 測試入口與驗證狀態

新增五項 `HAL.FutureCreation.EnergyAreas` 原生測試：

| 測試 | 目標 |
|---|---|
| ConfigurationAndResourceBoundary | 預設、非法值、擴張／壽命、標記 GE 不直接修改資源 |
| PeriodOverlapAndExitPreserveNaturalRecharge | 真正 World Timer、進區延遲、重疊不加倍、同配方不重置、離區保留自然回能 |
| StrongestRecipeDeathAndUnbindCleanup | 最強配方、來源銷毀、解除／重綁、死亡同步停止 |
| ExpandingBoundsExpiryAndDebugSpawn | 生成者、擴張覆蓋、Z 高度、到期清理、權威調試生成和空類不回退 |
| AcceptedPointsDebugTextCapAndPhase | 引擎 HUD DebugTextList、真實交易入帳、部分／滿容量、結算拒絕補能 |

`HAL.NetworkSmoke.EnergyAreas` 為兩個獨立進程的 Listen Server／Client 專項，主機出站注入 80 ms，檢查兩區、一次狀態、Owner 資源、Debug Text、移除一區後繼續、最後到期和客戶端不登記來源。測試沒有假設另一位玩家的能量會複製給客戶端，也不以到期後能量不變錯判自然回能。這不代表實測 RTT、四機、晚加入或畫面結果。

完成編譯後執行：

```powershell
.\Tools\TestEnergyAreas.ps1 -EngineRoot 'D:\Unreal Shit\UE_5.8'
```

此入口先跑 EnergyAreas、UltimateEnergy、HealingAreas、MovementAreas，再跑主客端能量區域專項；可加 `-SkipNetwork`。報告寫入新的 `Saved/EnergyArea/Tests_時間`；檢查至少五項新能量區域測試與其他三組回歸均存在，避免舊 DLL 漏測仍通過。只停止本腳本建立的測試行程。

**本次實際完成：** `git diff --check`、測試腳本 PowerShell AST 解析。工作區原有 `BP_SpringPunch.uasset` 的已暫存／未暫存內容均未處理，工作檔 SHA256 前後同為 `B1D3DBB091E4CDD1F5E39A6BAB2AD0DFC758A0428FC18D6B108C8D5E31925D24`。

**本次未完成：** 統一 Editor 構建於引擎 Build.bat 的 Source 前置檢查失敗，exit 999、0.08 秒，未進入 C++／UHT／連結。日誌 `Saved/BuildTool/BuildAndLaunch_20261127_165749_775_1aeebf`。沒有執行原生／雙端、Editor 畫面、Game Target、Cook、晚加入或四人實測，也不沿用團隊或其他環節成功結果。下一步在具備引擎存取權的正常團隊終端編譯、跑上述腳本，按結果修正與更新本文，再建立 BP 進場驗收。本輪未提交或 Push。
