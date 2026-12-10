# 隨機正面區域生成柱

`AHALArenaEffectGenerator` 新增 `Settings → Effects → Effect Pool`：`Traps` 為原有陷阱池，`Positive Areas` 為回血、回能、加速區域池。原有陷阱枚舉值、預設模式與 BP 引用保持相容，兩個池共用伺服器狀態機、轉盤減速、預告圈、倒數、柱子下沉／升起與聯機同步。

**目前 C++ 已接入；本輪編譯受引擎前置檢查阻擋，新 BP 尚未建立與驗證。** 既有 `BP_HALExpandingBoostArea` 已由 Editor 讀取確認，不在本次修改範圍。

## 生成規則

每根柱子等機率抽出當前池中的一種效果，允許連續重複。結果由伺服器決定，客戶端只呈現相同的結果與時間。流程是輪播 → 減速鎖定 → 範圍提示 → 反應倒數 → 生成區域 → 區域結束 → 柱子復位 → 下一輪。

| 正面池欄位 | 建議指定的既有 BP | 全息圖示欄位 |
|---|---|---|
| Healing Area Class | `BP_ExpandingHealingArea` | Healing Area Icon |
| Energy Area Class | `BP_ExpandingEnergyArea` | Energy Area Icon |
| Boost Area Class | `BP_HALExpandingBoostArea` | Boost Area Icon |

生成保留被選中 BP 自己的半徑、擴張時間、持續時間與效果配方；不以生成器的預設數值覆寫。每根柱子同時只擁有一個區域，區域結束後才開始下一輪。兩根柱子各自獨立；區域重疊依原有各接收器的規則處理。

預告範圍讀取該 BP 的 Maximum Radius。生成位置為柱子世界座標＋Base Effect Offset＋所選區域 Offset；不受柱子 Scale 影響。三個正面區域各自的 Offset 預設為世界 Z +110 cm，實際應讓區域圓柱涵蓋車輛中心，可依場地與柱子擺放高度調整。

預設等待比賽進入 Playing。比賽停止互動、結束、地圖退出或柱子被刪除時，停止生成並清除自己擁有的區域。生成器與區域照常透過自己的 EndPlay 清理車輛效果。

## BP 設定與擺放

完成完整 C++ 編譯並重開 Editor 後，以既有 `BP_HALArenaEffectGenerator` 複製建立獨立的 `BP_PositiveAreaGenerator`，把 Effect Pool 設為 Positive Areas，再指定上表的三個區域 BP。新 BP 可獨立設定時序、材質、三張圖示與各區域的位置偏移；既有陷阱 BP 繼續使用 Traps。

全息面板沿用原有三格材質，正面池的格位依序為回血、回能、加速。可使用現有的 `T_PickupProjection_Heal`、`T_PickupProjection_Energy`、`T_PickupProjection_Boost` 作為辨識圖示。正面池未指定完整三張圖示時顯示 HEALING／ENERGY／BOOST 文字，不顯示陷阱佔位圖。未指定 Forecast Material 時同樣採用文字。

拖入正式場地後，預設等比賽開始。預覽場地若需立即運作，可關閉 Wait For Match Start；比賽結束清理仍保留。轉盤與效果壽命分開：生成器只等待區域結束，不提前收掉區域或額外延長其壽命。區域 Class 無效時會停止並報錯，不偷偷縮小抽選池或改生其他效果。

本功能不接入道具補給的時間表、拾取球或其他隨機生成池，也不自動改動既有地圖。
