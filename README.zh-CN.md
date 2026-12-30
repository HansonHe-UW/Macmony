# Macmony

[![English](docs/assets/english.svg)](README.md)

[构建指南（英文）](docs/BUILD.md) · [测试记录（英文）](docs/STATUS.md) · [AGPL-3.0](LICENSE)

Macmony 在 Apple Silicon Mac 上运行 MateBook Pro 电脑版 HarmonyOS 7。它用 Apple 的 Virtualization.framework 启动精简 ARM64 Linux 虚拟机，在其中运行 [Droidmony v0.2.0](https://github.com/NarYuki/Droidmony/tree/v0.2.0) 运行时。macOS 应用负责窗口、输入、声音和图形显示。

**0.7.5 开发版**支持全屏、键鼠捕获、本地存档、离线启动、分辨率和刷新率设置，以及 HAP 导入。Metal 和 MetalFX 负责合成与放大，部分系统 Vulkan 绘制已交给 Apple GPU。第三方应用的通用 Vulkan 加速仍在开发中。[实机记录与已知问题](docs/STATUS.md)

0.7.5 支持在本地实例中保存 Mesa 着色器编译缓存，增加了可选的[离线性能分析工具](docs/BUILD.md#desktop-shader-cache-and-profiling)。主线不导出着色器二进制。渲染通道捕获与重放工具单独放在[实验分支](https://github.com/HansonHe-UW/Macmony/tree/perf-attribution)。

本仓库只发布源码、文档和脱敏测试摘要。固件、预装实例、密钥和编译好的应用均需在本地准备。为兼容已有存档，应用和数据目录沿用 `HarmonyRunner` 名称。

## 从源码开始

1. 按[构建环境](docs/BUILD.md#requirements)准备工具链和 Linux 内核。含 Vulkan 转译器的构建需要 macOS 27。安装前建议至少留出 38 GB 空间，固件下载另计。
2. 在仓库根目录运行以下命令。第一步准备固定版本的 SPIRV-Cross，第二步构建应用和安装器。构建过程不下载鸿蒙固件。

~~~sh
bash tools/prepare-cross.sh
./tools/bootstrap.sh --installer
~~~

3. 按[安装器说明](docs/BUILD.md#install-firmware)选择在线下载或本地导入，准备有权使用的固件。当前验证机型为 MateBook Pro（HAD-W24），系统版本为 HarmonyOS 7.0.0.105 SP10。
4. 打开 `build/HarmonyRunner.app`，进入「鸿蒙实例」。初次测试建议关闭「NAT 网络」并取消「保留更改」。请勿登录个人账号或输入个人信息。

## 运行开发版 0.7.5

按 ⌘R 启动。各版共用实例目录，请勿同时运行。仓库不提供登录后种子，首次启动需自行完成设置。

窗口右上角有六个图标。菜单栏的「虚拟机」「显示」「输入」提供对应选项，声音开关在「虚拟机」里。窗口内容区保留画面、状态和启停按钮，运行中可直接点「导入 HAP…」。

| 标题栏图标 | 选项 |
| --- | --- |
| 显示 | 分辨率、自定义分辨率、目标刷新率、合成方式、Vulkan 绘制转译、显示窗口帧间隔、Metal 高斯模糊、原生 Retina、简化特效、全屏 |
| 键盘和鼠标 | 捕获键盘和鼠标、Mac 滚动方向、松开鸿蒙里按住的键 |
| 处理器和内存 | 4 核 6 GiB、6 核 8 GiB（默认）、8 核 10 GiB |
| 网络 | NAT 网络、模拟插线 / 拔线 |
| 导入 HAP | 导入 HAP…、取消导入 |
| 实例和工具 | 保留更改、检查驱动、串口日志、查看保留副本、页面（环境自检 / 鸿蒙实例） |

- **保留更改**　首次勾选后点「创建并启动」。用完点「关机并保存」，等窗口确认成功。下次点「继续使用」。保留最近两代磁盘。
- **临时启动**　取消「保留更改」。优先从 `preview-seed-login` 创建副本，进入锁屏后手动解锁。缺少匹配种子时依次尝试 `preview-seed-v3` 和初始安装盘。「结束会话」会丢弃本次改动，两种模式都保留种子和初始盘。[种子与向导切换](docs/BUILD.md#preview-seeds-and-local-saves)
- **导入 HAP**　只选可信的本地包，每次一个，最大 512 MiB。启动前选包，窗口下方显示「启动后安装 某某.hap」，可点「取消选择」或在菜单点「取消导入 某某.hap」。运行中导入立即安装，等结果返回后可继续导入。系统拒绝原包时会自动用本实例密钥重签并重试一次。依赖原证书的功能可能不可用。
- **显示**　可选 1280 × 720、1440 × 900、1600 × 900、1920 × 1080、1920 × 1200 或「适配此屏幕」。也可手动输入偶数宽高（800 × 600 到 3840 × 2400）。适配时扣除顶部摄像头区域。Retina 默认关，开启后宽高各翻倍，密度为 304 dpi。翻倍后宽超过 3840 或高超过 2400 时不可开启。目标刷新率可选 30、60、90、120 Hz，默认 30 Hz。设置在下次启动生效。选「恢复默认显示设置」可回到 1280 × 720、30 Hz，关闭 Retina。
- **图形加速**　启动前打开「显示」。使用 MetalFX 空间放大时，可将 1512 × 950 放大到 3024 × 1900。要比较原生文字效果，选「Metal 合成」并打开「原生 Retina」。新路径需要 macOS 27 的自定义 Virtio 设备。也可选「软件合成」回退。
- **Vulkan 绘制转译**　启动前选择「显示 → Vulkan 绘制转译」。建议使用「自动（跳过小区域）」。新版会复用完全相同的绘制和模糊结果。「批量转译（实验）」能把符合条件的 6 或 7 次连续滤波交给 Apple GPU 一次提交，仍有跨虚拟机等待。想对照 0.7.2 的绘制策略可选「所有兼容绘制（实验）」。也可关闭转译，保留 Metal 合成和 MetalFX。状态栏的「VK → Metal」表示本次会话至少有一条 `vkCmdDraw` 由 Apple GPU 绘制并回传。仅接管匹配并通过像素对照的管线。若出现卡顿或错色，可在下次启动前单独关闭此选项。[转译范围与限制](docs/STATUS.md#074-batching-and-caching)
- **显示窗口帧间隔**　在「显示」菜单里随时开关。画面右上角显示最近的窗口呈现间隔中位数与 P95。数值越大，等待越久。桌面静止时读数自动消失。该读数不区分重复内容。[测试方法与边界](docs/BUILD.md#frame-timing)
- **Metal 高斯模糊（实验）**　仅在 Metal 或 MetalFX 模式可用。开启时，系统渲染服务的 Vulkan 毛玻璃特效可将两次滤波交给 Apple GPU，收到回执后状态栏出现 GPU 图标，绘制转译生效后优先显示「VK → Metal」。其余绘制仍走 Lavapipe。[验证范围](docs/STATUS.md#071-vulkan-effects)
- **声音**　在「虚拟机」菜单中勾选「通过 Mac 播放声音」，默认开启，下次启动生效。使用 Mac 默认输出设备，未接入麦克风。
- **全屏与输入**　运行中进入全屏只显示等比缩放的桌面，自动捕获键鼠。⌘Tab、⌘空格、⌘Q 等交给鸿蒙，Mac 指针在桌面上隐藏，仍可移出窗口。按 ⌃⌥ 释放，全屏下点击桌面可重新捕获。窗口模式可手动开启。退出全屏或窗口失焦时自动释放。「Mac 滚动方向」默认开，切换立即生效。
- **网络**　每次重开 Mac 应用默认启用 NAT。要离线使用，启动前关闭「NAT 网络」。模拟插拔线只改变鸿蒙侧的以太网状态，Linux NAT 仍可联网。
- **检查驱动**　在实例的 APFS 副本里分别直接加载驱动和经鸿蒙系统 Vulkan 加载器读回图像，每条路径核对 4,096 个像素。
- **环境自检**　从「实例和工具 → 页面」进入，点「运行验证」。测试机写盘、关机、重新读回，再运行约 10 秒图形测试后自动关机。此操作不安装固件。

预览使用 Docker Desktop 内附的 LinuxKit ARM64 内核，应用侧使用 Mesa Lavapipe，无需启动 Docker 服务。桌面时区在启动时读取，Mac 更改时区后下次启动生效。

仅桌面启动 `BOOT` 和 `SESSION` 可使用 NAT 网络。安装、校验、驱动探测与环境自检均无虚拟网卡。桌面会话不共享 Mac 用户目录。首次设置可能用实例设备标识连接华为服务器，请勿登录个人账号或输入个人信息。

## 已验证

| 验证项 | 验证结果 |
| --- | --- |
| 0.7.5 着色器缓存 | 无网卡临时实例关机重启后保留缓存。关闭绘制转译时也能采集 Vulkan 统计。[验证记录](docs/STATUS.md#075-shader-cache-and-profiling) |
| 0.7.4 批量转译 | 已在 Apple GPU 上捕获同一次提交内的连续 Vulkan 绘制，测过临时副本的过渡、指针和系统浮层。仅覆盖特定系统管线。[批量绘制与对照](docs/STATUS.md#074-batching-and-caching) |
| 0.7.3 帧间隔 | 自动跳过小绘制，MetalFX 放大和显示晚于共享缓冲读取完成。已做临时副本对照和真实窗口计时。[测试记录](docs/STATUS.md#073-frame-pacing) |
| 0.7.2 Vulkan 绘制 | 在本机看到系统渲染服务的四组绘制管线使用 Apple GPU 返回的结果。正常关机和离线冷启动通过。[绘制与捕获记录](docs/STATUS.md#072-vulkan-draws) |
| 0.7.1 Vulkan 特效 | 系统渲染服务在 Apple GPU 上执行高斯滤波，抽样核对 GPU 回传值。[Vulkan 特效记录](docs/STATUS.md#071-vulkan-effects) |
| 0.7 Metal 与 MetalFX | 两次开机抽帧合成逐像素一致，窗口已显示锁屏。[合成与放大记录](docs/STATUS.md#07-metal-and-metalfx) |
| 0.6 声音与显示 | Mac 混音器收到两段测试音和中间的静音。四档目标刷新率均有启动与关机记录。[测试条件与证据](docs/STATUS.md#06-audio-and-display) |
| M0 | 中断恢复、4 次冷启动、3 轮写盘读回均通过。静态 ARM64 ELF 经 msh 运行，退出码为 42。[冷启动记录，第 1–18 行](docs/validation/smoke.txt) |
| M1 | 使用上游 gralloc 的 600 帧像素测试通过，含双图层和延迟同步。[图形日志，第 13–21 行](docs/validation/graphics.txt) |
| M2 | 6 个选定分区的 SHA-256 匹配，安装后经独立冷启动复核。[安装日志，第 1–17 行](docs/validation/firmware.txt) |
| M3 驱动 | 直接加载 ICD 和通过鸿蒙系统 Vulkan 加载器分别读回 4,096 个正确像素。[驱动日志，第 18–36 行](docs/validation/driver.txt) |
| M3 画面 | 登录后种子启动到锁屏，时钟、壁纸和头像可见。见[锁屏和时区说明](docs/STATUS.md#post-setup-seeds-and-time-zones)。 |
| M3 网络 | 桌面租约、鸿蒙进程的 HTTPS 请求和模拟插拔线复测通过。NetConn 仍返回 201。[串口节选，第 4–21 行](docs/validation/network-0.4.txt) |
| 导入保护 | 错误机型、错误版本、截断包、空间不足和实例登记保护共 5 项通过。见[测试用例](tests/import_errors.py)。 |
| 0.5 桌面会话 | 默认配置和 Retina 测试配置（3024 × 1964、304 dpi）均完成启动、保存和离线冷启动。[会话日志与行距采样](docs/STATUS.md#display-and-scrolling) |
| HAP | 墨板和记得卡片在运行中导入，文舟在启动前选包。三个包均由 `bm` 报告安装成功。[逐包日志](docs/STATUS.md#05-local-saves-and-hap-installation) |

## 用户确认

**0.6**　基本声音播放通过人工测试。

**0.5**　窗口内操作，无截图归档。

- 自带浏览器正常，文舟可以打开，网页版 bilibili 和 YouTube 视频可以播放。
- 全屏和键鼠捕获实测通过。
- M4 应用数据跨重启保存实测通过。

## 项目入口

- [构建、安装与复测](docs/BUILD.md)
- [分区与冷启动检查](docs/validation/firmware.txt) · [驱动检查](docs/validation/driver.txt) · [当前启动进展](docs/STATUS.md)
- [验证记录与解释](docs/validation/README.md) · [冷启动记录](docs/validation/smoke.txt) · [图形日志](docs/validation/graphics.txt)
- [macOS 窗口](macos/LabApp.swift) · [虚拟机管理](macos/Machine.swift) · [Linux 初始化](guest/init.c)
- [软件绘制](bridge/render.cpp) · [显示服务](bridge/server.cpp) · [上游改造](tools/adapt.py)
- [固件下载](installer/download.py) · [实例管理](installer/instance.py) · [客体安装](installer/Install.kt) · [实例签名](installer/Sign.kt)
- [真实驱动验证](guest/runtime/probe.c) · [隔离运行](installer/probe.py)

## 里程碑边界

0.7.5 是开发测试版。第三方 HAP 自身的着色器尚未覆盖。部分图标仍有方块，拖动偏移、四角定位、按键粘连、音频设备切换和长时间稳定性仍待验收。目标刷新率和合成提交数不能证明实际显示帧率。[未解决的问题](docs/STATUS.md#open-issues)

M4 的自动化测试只读回磁盘标记，应用内数据由用户手动核对。详见[验收范围](docs/STATUS.md#scope-of-verification)。登录后种子和本地存档含本机账户数据，仅供本地使用。

## 致谢与许可

感谢 [NarYuki/Droidmony](https://github.com/NarYuki/Droidmony) 提供运行时和驱动基础。Macmony 沿用 [GNU AGPL v3](LICENSE)。第三方组件各自遵循原许可，参见[依赖与改造说明](docs/BUILD.md#dependencies-and-licensing)和[上游第三方声明](https://github.com/NarYuki/Droidmony/blob/v0.2.0/THIRD_PARTY.md)。

Macmony 是独立实验项目，与华为及 Apple 无隶属或授权背书关系。
