# 让 Android Auto+ 支持国内小米手机投屏：可行性调研

> 调研日期：2026-12-30。本文只做技术选型与落地评估，未改动任何代码。
> 结论先行：**短期最省事的是让小米手机装 AARE（开源 Android Auto 手机端）复用现有 AA 协议栈，车机零改动；真正的“原生支持小米 CarWith”需要在车机端新增百度 CarLife+ 车机协议（小米 CarWith 内置 CarLife 通道），无线优先、USB 需先验证。ICCOA Carlink 原生实现不可行。**
>
> **实测更新（2026-12-30）**：路线 A（国行小米手机装 AARE + 原作者 VBF + USB 有线）已实测通过，车机能够连接并正常显示画面。路线 A 从“待验证”转为“已验证可用”，可先作为正式用法交付；路线 B/C 暂无必要启动。剩余可选验证：触摸、音频、导航播报、方控语音键、锁屏/重连、无线 5277。

## 1. 现状与问题

本项目是 Volvo Sensus IHU 3.2（兼容 3.0）上的 Android Auto 车机端：

- 协议核心：`core/aa.c`（TLS + 自写 protobuf + AA 通道），与车机无关。
- 两条链路：`src/usb.c`（车机自带驱动 `aoap.dll` 把手机切到 AOA accessory，再 bulk 读写）、`src/net.c`（车连手机热点，TCP 连接手机 `5277`）。
- 呈现：`video.c` / `graph30.c` 解 H.264，`screen.c` 显示，`sound.c` / `mic.c` 音频与麦克风，`session.c` 把协议回调接到车机。

国行小米（MIUI / HyperOS 国行）默认没有 GMS，也没有系统级 Android Auto 入口，Google 的 Android Auto 国家/地区列表也不含中国大陆。因此**国行小米开箱连不上本项目**；装 Play 商店或 AA APK 通常也补不出系统集成，刷国际版/小米.eu 则要解锁、清数据且有保修/银行 App 风险。

注意：Android Auto 投影协议（AAP）本身不是 Google 独占的软件，Google 独占的是车机证书签发；手机侧存在开源替代实现 AARE。

## 2. 四条可选路线对比

| 路线 | 小米手机侧 | 车机侧要做什么 | 开放程度 | 结论 |
|---|---|---|---|---|
| **A. AARE + 现有 AA 栈** | 安装 AARE APK（无需 GMS / root） | 基本不改，只做兼容性验证与少量适配 | AARE 为 GPL-3.0；本项目已实现 AAP | **先验证，1–3 天，性价比最高** |
| **B. 车机端实现 CarLife+ 协议** | 系统自带 CarWith（2.0.1+）选“CarLife 连接”，另装小米应用商店的“智能车载百度CarLife+组件” | 新增 `core/carlife.c` 与会话分支，接现有解码/音频/触摸 | 百度 Apollo DuerOS 车机库 Apache-2.0（基础版，无线部分未开源）；CarOne GPL-3.0 已实机验证 CarWith | **推荐的中期方案，约 6–10 周** |
| **C. 车机端实现 ICCOA Carlink** | CarWith 原生 Carlink（查拉 1.0/1.5/1.6/2.0） | 需要联盟车机端 SDK + 认证 | SDK 闭源（Android dex + native），未认证车机手机端不识别 | **不可行**（WinCE 也跑不了 dex，且无 BLE 外设/Wi-Fi Direct） |
| **D. Miracast 接收端** | 系统“无线显示/投屏” | 自研 Miracast sink（RTSP/RTP/UIBC + Wi-Fi Direct） | 通用标准，有 Linux 开源实现 | **不推荐**：Sensus 无线只能 STA，没有 P2P；手机侧通常不回传 UIBC，无触摸，DRM 视频黑屏 |

补充：华为/荣耀的 HiCar 同样要授权 SDK + 认证，且纯血鸿蒙无法装 APK，不在本次“小米”范围内，仅作对照。

### 2.1 小米 CarWith 的协议能力（事实核对）

- CarWith 早期走 **ICCOA Carlink**（小米 / OPPO / vivo 发起的智慧车联开放联盟）：MIUI 13 / HyperOS 1.0 + Android 13 起支持 Carlink 1.0（经典投屏）与 1.5（融合桌面全屏）；Carlink 1.6 / 2.0 需要 HyperOS 2.0 + Android 15 + CarWith 3.6.0 及以上。
- CarWith 从 **2.0.1（2023-12）** 起增加 **“CarLife 连接”**（百度 CarLife+ 通道），分有线连接和无线连接（热点连接 / 无感连接），需安装“智能车载百度CarLife+组件”。社区项目 CarOne、QPlay 均实测/列出 CarWith（`com.miui.carlink`）可走 CarLife+ 通道出画面。CarWith 3.x 目前仍保留 CarLife 通道。
- 满血 Carlink 体验（融合桌面等）依赖认证 SDK；CarLife 通道是普通车机可自研对接的公开面。

## 3. 路线 A：AARE 复用现有 AA 栈（车机零改动）

**做法**：小米手机从 GitHub Releases 安装 `aare-<version>.apk`（允许未知来源），完成权限/通知访问/车机音频引导；USB 插入车机 Android Auto 口（即本项目 `usb.c` 使用的那个 USB 口）；首次连接在 AARE 通知或主页点 **Trust** 信任车机证书；再去 AARE 设置里选应用。

**为什么可行**：

- AARE 是 Android Auto 手机端的开源重实现（GPL-3.0，Android 7+），不依赖 Google Play 服务与账号，设计目标就是“无谷歌的 Android Auto”。
- 车机侧无需任何改动：`usb.c` 已经通过 `aoap.dll` 做标准 AOA accessory 切换，对手机来说与一台原厂 AA 车机无异；`core/aa.c` 也不校验证书链，只内置了 OpenAuto Prodigy 的车机证书供手机校验，AARE 首次 Trust 即可。
- AARE 已收录 78 台车机的尝试记录（32 正常 / 24 有问题 / 22 不行），说明它对“标准 AA 车机”的 USB 协议兼容面较广。

**限制与待验证**：

- AARE 是另一套车载桌面（8 种主题、AndroidX Car App Library 应用如 CoMaps / Organic Maps / OsmAnd 等）；Google Maps / Waze 不 root 时只能把“下一转”推送到仪表/仪表盘（本项目能否消费这类通知需验证），完整投屏需要 root + Xposed 模块。
- 需要用户额外装 APK，不是“系统自带 CarWith”的体验。
- 无线：AARE 要求先与车机蓝牙配对，由它自己起无线链路；而本项目 `net.c` 的模型是“车机加入手机热点 → 连手机 5277（Start head unit server）”，没有实现车机蓝牙侧的 AA 无线发现（源码注释明确说车机蓝牙服务由车厂整体注册，未触碰）。**USB 有线是最可能直接跑通的路径；无线需实测 AARE 是否能在手机热点下暴露 5277 服务端。**
- HyperOS 的后台限制：需把 AARE 设为自启动/无省电限制。
- 许可证：AARE 为 GPL-3.0，手机端独立运行，不并入本项目代码，仅作为兼容客户端使用。

**验证步骤（半天内可完成）**：装 AARE → 插车机 USB 口 → 车里看 `view.log` 是否走到 `[aa] stage: running` → 测画面、触摸、音乐、方向盘键。成功即“国行小米 + 本项目”立即可用，无需发版。

## 4. 路线 B：车机端实现 CarLife+ 协议，对接小米 CarWith

### 4.1 协议与开源参考

CarLife+ 是百度定义的车机-手机互联协议，车机端做连接、协议解析、视频解码、音频播放、触摸回传，业务逻辑全在手机端。公开资料/社区实测给出的要点：

- **通道模型**：车机作为客户端连接手机监听的 6/7 个 TCP 端口；CMD 7200←7240、VIDEO 8200←8240、MEDIA 9200←9240、TTS 9201←9241、VR 9202←9242、TOUCH 9300←9340，另有 DATA 9440。帧头小端：CMD/CTRL 8 字节（`len:u32, type:u32`），VIDEO/MEDIA/TTS/VR 12 字节（`len, timestamp, type`）；载荷上限 CMD 40 KiB、VIDEO 600 KiB、MEDIA 100 KiB、TTS/VR 50 KiB、CTRL 10 KiB。
- **消息**：protobuf 编码；高半字节区分通道，`0x…8xxx` 为车机→手机。例如 `HU_PROTOCOL_VERSION=0x00018001`、`VIDEO_ENCODER_INIT=0x00018007`、`VIDEO_DATA=0x00020001`、`TOUCH_ACTION_DOWN=0x00068002` 等。
- **握手顺序**：`HU_PROTOCOL_VERSION → PROTOCOL_VERSION_MATCH_STATUS → HU_INFO → VIDEO_ENCODER_INIT → VIDEO_ENCODER_INIT_DONE → VIDEO_ENCODER_START`；`INIT_DONE` 未到就发 START 会被静默丢弃（黑屏无报错）。
- **视频**：H.264 Annex-B 裸流，当前版本 VIDEO 通道为 AES/ECB 密文；4.x 还有 RSA/AES 鉴权流程。分辨率/帧率通过 `VIDEO_ENCODER_INIT` 协商（按车机屏 800×480 / 1280×720 报）。
- **音频**：MEDIA / TTS / VR 三路 PCM，48 kHz 双声道 16 bit。
- **触摸**：TOUCH 通道；DOWN/MOVE/UP 是各自独立的消息类型，载荷是小端 `u32 x, u32 y`（定长结构体，不是 protobuf）；另有硬按键/方控消息（如 0x68008）。
- **开源参考**：
  - 百度 `ApolloAuto/apollo-DuerOS`（Apache-2.0，镜像 `gitee.com/carlinkit/apollo-DuerOS`）：`CarLifeVehicleLib` 是跨平台 C++ 车机库，README 明确说 CarLife+ 车机端支持 Android / Linux / **WinCE** / QNX；**无线连接部分未开源**（需与百度签约获取 spec）。基础版年代较早（约 CarLife 3.0 时代），对当前 4.x 的鉴权/加密可能不够。
  - `taksssss/carone`（GPL-3.0，Kotlin，约 3.6 万行）：车机端实现，2026-12 实测 OPPO Car+ / 小米 CarWith 经 CarLife+ 通道出画、音频、触摸；当前 CarLife+ 的认证、加密、视频格式协商都有覆盖。**GPL-3.0 与本项目 GPL-3.0 兼容，可直接参考移植。**
  - `deku772/QPlay`（AGPL-3.0）：同时有 CarLink / CarLife / HiCar / CarPlay，CarLife 有线+无线均实车跑通，记录了 AOA bulk 封包、UDP 7999/8999 发现、蓝牙自动唤醒等细节。**AGPL 代码不要直接复制进 GPL-3.0 项目**，只作为协议事实参考。
  - `jiuzihe36/CarPlusPlus`、`deku772/MiAuto`（AGPL）：Android 车机端，嵌入闭源 `icar-sdk.dex` 实现 ICCOA CarLink，印证 Carlink 必须用联盟 SDK。

### 4.2 传输通道选择

**无线 LAN（建议先做，风险低）**

- 方向与现有 AA 无线一致：手机开热点，车机（`net.c`）连入手机热点；手机侧 CarWith 的 CarLife 组件监听 7240 等端口，车机作为 TCP 客户端连过去。`net.c` 已有的网关/两跳 traceroute/`phone_address`、Winsock 非阻塞 socket、防火墙放行 `permit_ask` 都可复用，只是把 5277 换成 7240/8240/... 这一组端口。
- 发现：CarLife 无线在局域网内用 UDP 7999 beacon / UDP 8999 查询（QPlay 实测），车机可以监听 beacon 或扫 `/24` 的 7240 端口，自动找到手机 IP。
- 触发：CarWith 的 CarLife 无线连接需要在手机端发起一次（CarWith → CarLife 连接 → 无线连接/热点连接）；QPlay 记录“首次手机手动连一次，之后车机用蓝牙 HFP AT 指令自动唤醒手机 CarLife+”。本项目 `net.c` 不注册/不控制车机蓝牙服务（车厂整体接管），所以 **v1 只能要求用户在手机上点一次**；想做到“上车无感”，需要另做车机蓝牙 HFP 客户端，CE 蓝牙栈风险大，建议列为后续可选项。
- 车机侧不需要 `aoap.dll`，不涉及 USB 描述符问题。

**USB 有线（后做，先验证一个关键前提）**

- QPlay/CarOne 的 CarLife USB 是 **AOA bulk**（不是 ADB）：主机把手机切到 AOA accessory，然后在 bulk 上跑带端口复用头的 CarLife 通道（QPlay 的做法是 AOA bulk → 本机回环端口泵 → CarLife 协议栈）。
- 本机 `usb.c` 已经通过 `aoap.dll` 完成 AOA 切换，并把 bulk 作为字节流暴露给 `ReadFile/WriteFile`，**但 accessory 的 manufacturer/model 描述字符串由驱动决定**，且驱动只对注册过的手机（`REGISTER`）做切换。**必须先验证**：小米 CarWith 的 CarLife+ 组件是否会把本车 `aoap.dll` 的 AOA 设备识别为 CarLife 车机（还是只认 AA 描述符）。若识别，再在应用层补 AOA 端口复用头即可；若不识别，USB 路线放弃，或只能无线。
- 传统 CarLife 的“USB 调试 + `adb forward`”在 CE 上不可行：没有 ADB host 驱动，也拿不到裸 USB 端点（车机只暴露 `DUM0:` 与 `AOA1:`）。

### 4.3 代码落点（对照现有代码）

| 现有文件 | 现状 | CarLife 需要做的事 |
|---|---|---|
| `core/aa.c/.h` | AA 协议核心（TLS、pb、通道、事件回调） | 新增并列的 `core/carlife.c/.h`：帧层（8/12 字节头）、多通道复用、protobuf 消息、握手/鉴权/AES、H.264 Annex-B 分帧、PCM 分帧、触摸/方控、心跳超时。复用 `core/util.c` 的 `pb_*`；AES/RSA 用已在 `third_party/bearssl` 的 BearSSL；无需 TLS |
| `src/session.c` | 直接绑定 `aa_*`，把事件转成 video/sound/mic/dim | 抽一层“手机会话”接口或内部按 `g_set.phone_proto` 分支；`carlife` 分支把视频回调接到 `video_push`（需对齐现有“一帧 H.264 / ts / config”语义）、三路音频接到 `sound_data` 的 MEDIA/GUIDANCE/SPEECH 槽、VR 上行接 `session_mic`、触摸/按键复用 `fingers.c` 与 `session_touch` |
| `src/video.c` / `graph30.c` / `clusterdec.c` | OpenMAX（3.2）或 Graph30（3.0）解 H.264 | 基本复用；3.0 只支持 1280×720@30 取中间 640 列，CarLife 需把 `VIDEO_ENCODER_INIT` 报成对应分辨率；视频 AES 解密放在喂解码器之前 |
| `src/sound.c` / `mic.c` | 三路 PCM（48k/16k 单声道回放与麦克风） | 三路 PCM 输出可直接复用；采样率/声道格式按 CarLife 固定 48 kHz 立体声对齐；VR 通道做上行麦克风 |
| `src/net.c` | TCP 5277 客户端 + 手机发现 + 防火墙放行 | 增加 CarLife 模式：目标端口组 7240/8240/9240/9241/9242/9340，UDP 7999/8999 发现，手机 IP 定位逻辑复用 |
| `src/usb.c` | 经 `aoap.dll` 切 AOA + bulk 收发 | 若 USB 验证通过：在 AOA 字节流上解/封 CarLife AOA 复用头；热插拔与“车机自带 AA”占位逻辑不变 |
| `src/settings.c` / `qml/*` / `src/shell.cpp` | 设置与状态页 | 增加“手机协议：Android Auto / 小米 CarWith（CarLife）”及对应连接阶段文案；`app.conf`/包名/服务不改 |
| `src/dim.c` / `cluster.c` | AA 第二屏（歌词/转向/实时地图） | CarLife v1 不接：没有与 AA 等价的双屏 map 管线；歌词/导航卡片是否能从 CarLife 的导航消息里拿到，后续再评估 |
| `tests/` | `emulate.py` 等 PC 端模拟 | 新增 CarLife 假手机（PC 上跑握手/视频/触摸闭环），仿 `tests/emulate.py` 的故事式用例 |

### 4.4 分阶段工作与工作量（单人、熟悉本代码后粗略估计）

| 阶段 | 内容 | 估计 |
|---|---|---|
| M0 前提验证 | PC 上用 CarOne/QPlay/抓包复现 CarWith 无线+有线握手；验证 `aoap.dll` 描述符是否触发 CarLife；验证车机连手机热点后到 7240 的连通性 | 2–3 天 |
| M1 无线打通 | `core/carlife.c` 握手/鉴权/AES + 视频通道出画 + 触摸回传 + 三路音频 + 发现 | 2–3 周 |
| M2 产品化 | 会话抽象、设置/状态页、断线重连、日志、方控、麦克风、分辨率协商、CE/ARM 性能调优 | 2–3 周 |
| M3 USB AOA（可选） | AOA 端口复用、热插拔、与 AA 互斥、防车机自带 AA 抢占 | 2–3 周（前提 M0 通过） |
| 合计 | 无线可用版 ≈ 4–6 周；含 USB ≈ 6–10 周 | — |

### 4.5 风险清单

1. **协议版本漂移**：CarWith 的 CarLife+ 组件随 HyperOS/应用商店更新可能改鉴权、加密、消息集（4.x 相对 3.0 已加 RSA/AES 鉴权）；需按版本抓包适配，不能保证“一次写死”。
2. **车机端是否被 CarWith 认可**：CarWith 目前对 CarLife+ 通道较开放（CarOne/QPlay 实测可连），但它是闭源组件，未来是否加车机白名单/签名校验无法保证。
3. **无线“无感”难**：不做蓝牙 HFP 就只能手机点一次；车机蓝牙服务被车厂接管，强行接 HFP 风险与工作量都高。
4. **CE 性能**：CarLife 视频走软解（尤其 IHU 3.0），1080p 较重；建议默认限 1280×720@30，必要时降到 800×480；AES 解密与视频解码同线程要留余量。
5. **功能缺口**：没有 AA 的仪表卡片/实时地图双屏；方控按键映射依赖 CarLife 0x68008 协议码，需要按 `wheel.c` 现有键值映射。
6. **合规/许可**：CarLife 是百度私有协议，Apollo 开源仅车机端基础库且无线未开源；参考 CarOne（GPL-3.0）可兼容本项目，QPlay（AGPL-3.0）只作事实参考；不要分发 ICCOA 闭源 dex。

## 5. 不推荐的路线及原因

- **ICCOA Carlink 原生**：车机端 SDK 由联盟发给车厂/Tier1 并需认证，未认证设备手机端不会识别；现存开源方案（QPlay、Car++、MiAuto）全都是“Android 车机 APK 内嵌闭源 `icar-sdk.dex`”，依赖 Android 运行时、BLE 广播（UUID 0xFCFB）、Wi-Fi Direct/P2P、AOA。Sensus 是 Windows CE 7，既跑不了 dex 也没有这些系统能力；自研则撞认证墙，且没有公开协议规范。**直接排除。**
- **Miracast 投屏**：小米“无线显示”是 Miracast，需要 Wi-Fi Direct（P2P）；Sensus 无线只能以 STA 加入热点，没有 P2P 接口；手机侧一般不支持 UIBC 反向触摸；DRM 内容会黑屏；只是镜像，不能像 CarWith 那样在车机上操作。**价值低，放弃。**

## 6. 建议的推进顺序

1. **本周先做路线 A 验证**（零代码）：小米手机装 AARE，插车机 AA 口，看现有 AA 栈能否直接出画/触摸/出声；记录机型、HyperOS 版本、AARE 版本与 `view.log`。若 USB 跑通，先给用户一份“国行小米用法说明”，不必等 CarLife。
2. **并行做 M0 前提验证**（2–3 天）：在 PC 上按 CarOne/QPlay 复现 CarWith 的 CarLife 无线/有线连接并抓包；重点确认 `aoap.dll` AOA 描述符能否触发 CarWith 的 CarLife+ 组件；确认车机连手机热点到 7240 的路径。
3. **M0 通过后上路线 B（无线优先）**：新增 `core/carlife.c` + `session.c` 分支 + 设置项，先做到“CarWith 画面 + 触摸 + 音乐 + 导航播报”，再补麦克风、方控、断线重连；USB 有线单独立项。
4. 若路线 A 的无线也能跑通（AARE 在手机热点下暴露 5277），则“国行小米无线”也可零改动解决，优先级可再调整。

## 7. 参考来源

- 本项目：`README.md`、`docs/DETAILS.md`、`src/usb.c`、`src/net.c`、`src/session.c`、`core/aa.h`、`core/util.h`
- AARE（开源 Android Auto 手机端，GPL-3.0）：https://github.com/prototux/AARE
- 小米 CarWith 的 CarLife 连接（CarWith 2.0.1 更新与使用说明，小米社区）：`https://web.vip.miui.com/page/info/mio/mio/detail?postId=43213668`、`...?postId=43798594`
- ICCOA Carlink 机型/版本支持与车机端 SDK 说明：https://www.iccoa.cn/site/iccoaCase 、https://www.iccoa.cn/news/42.html
- 百度 CarLife 车机端开源库（Apache-2.0）：https://gitee.com/carlinkit/apollo-DuerOS
- CarOne（CarLife 车机端，GPL-3.0，实测 CarWith）：https://github.com/taksssss/carone
- QPlay（多协议车机端，AGPL-3.0，CarLife 有线/无线实测与连接细节）：https://github.com/deku772/QPlay
- CarPlay/CarLife/ICCOA 可行性对比记录：https://github.com/chery-coder/DiPlay-Legacy-Android/blob/main/docs/PHONE_LINK_PROTOCOLS.md
- CarPlusPlus（内嵌 ICCOA 闭源 dex 的 Android 车机端）：https://github.com/jiuzihe36/CarPlusPlus/blob/main/README.zh-CN.md
