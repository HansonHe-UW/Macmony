# Macmony

[![简体中文](docs/assets/zh-CN.svg)](README.zh-CN.md)

**Run the PC edition of HarmonyOS 7 on an Apple Silicon Mac.** Macmony is an experimental macOS app that boots a small ARM64 Linux virtual machine with Apple's Virtualization.framework. The VM runs [Droidmony v0.2.0](https://github.com/NarYuki/Droidmony/tree/v0.2.0). The Mac app handles the window, keyboard, mouse, audio output and display.

[Build from source](#build-from-source) · [Test results](#test-results) · [Known limitations](#known-limitations) · [AGPL-3.0](LICENSE)

**Development build 0.7.5** supports full screen, local saves, offline sessions, HAP installation, custom resolutions and selectable refresh rates. Metal composites the desktop and MetalFX can upscale it. The Apple GPU also handles selected Vulkan draws from the system renderer. Most rendering still runs on the CPU through Mesa Lavapipe.

Version 0.7.5 keeps compiled Mesa shaders in each saved instance and adds optional, offline [performance diagnostics](docs/BUILD.md#desktop-shader-cache-and-profiling). The default build does not export shader binaries. The [experimental branch](https://github.com/HansonHe-UW/Macmony/tree/perf-attribution) contains separate render-pass capture and replay tools.

This repository contains source code, documentation and sanitized test summaries. It does not include firmware, preconfigured disks, signing keys or a prebuilt app. The executable and data directory still use the name `HarmonyRunner` to keep existing saves compatible.

## Build from source

The tested firmware is **HarmonyOS 7.0.0.105 SP10** for the **MateBook Pro (HAD-W24)**. Allow at least 38 GB of free space for installation, plus roughly 12 GB for the firmware download.

1. Prepare the [toolchain and Linux kernel](docs/BUILD.md#requirements). The build with Vulkan translation requires macOS 27. By default, Macmony uses the ARM64 LinuxKit kernel bundled with Docker Desktop. You can leave the Docker service stopped.
2. Run the following commands from the repository root. They prepare the pinned SPIRV-Cross dependency and build the app and installer. Firmware is downloaded separately.

   ~~~sh
   bash tools/prepare-cross.sh
   ./tools/bootstrap.sh --installer
   ~~~

3. Use the [installer](docs/BUILD.md#install-firmware) to download the supported firmware or import a local package you have permission to use.
4. Open `build/HarmonyRunner.app` and select **HarmonyOS Instance**. For a first test, turn off **NAT Network** and leave **Keep Changes** unchecked. Press **⌘R** to start.

> [!IMPORTANT]
> Setup may send the instance's device identifiers to Huawei services when online. Avoid signing in to a personal account or entering personal information. NAT defaults to on each time you reopen the Mac app.

The app's menus are in Simplified Chinese. The English labels below follow the order of the controls in the [Chinese README](README.zh-CN.md).

## Run Macmony

Complete setup on the first boot. Macmony ships without a disk that has already finished setup. All versions share the same instance directory, so run only one version at a time.

The six toolbar menus appear in this order from left to right. You can also use the **Virtual Machine**, **Display** and **Input** menus in the macOS menu bar.

| Toolbar menu | Controls |
| --- | --- |
| Display | Resolution, target refresh rate, compositor, Vulkan translation, frame intervals, Gaussian blur, Retina, reduced effects and full screen |
| Keyboard and Mouse | Capture input, use Mac scrolling direction and release held keys |
| CPU and Memory | 4 cores / 6 GiB, 6 cores / 8 GiB (default), or 8 cores / 10 GiB |
| Network | NAT and simulated Ethernet cable connection |
| Import HAP | Select a package or cancel a pending import |
| Instance and Tools | Keep changes, check drivers, view serial logs or a retained disk copy, and switch between the self-test and the desktop |

### Save or discard a session

- **Keep a local instance.** Enable **Keep Changes** and choose **Create and Start**. When finished, choose **Shut Down and Save** and wait for confirmation. Choose **Continue** next time. Macmony retains the two most recent disk generations.
- **Try a temporary session.** Leave **Keep Changes** off. Macmony first tries to clone `preview-seed-login`, then `preview-seed-v3`, and finally the original installation. Unlock the desktop manually if it starts at the lock screen. **End Session** discards changes to the clone. Both modes preserve the seeds and original disk. [Preview seeds and first-run setup](docs/BUILD.md#preview-seeds-and-local-saves)

Local saves and post-setup seeds contain account data. Keep them private. The guest reads the Mac's time zone at startup. Restart the session to pick up a time zone change.

### Install a HAP

Choose **Import HAP** and select one trusted local package up to 512 MiB. Before boot, the app shows the queued filename and lets you cancel the import. During a session, installation starts immediately. Wait for the result before importing another package.

If HarmonyOS rejects the original package, Macmony signs it with the instance key and retries once. Features that depend on the original certificate may stop working.

### Configure the display

Choose a preset, **Fit This Screen**, or a custom resolution with even dimensions from 800 × 600 to 3840 × 2400. Presets include 1280 × 720, 1440 × 900, 1600 × 900, 1920 × 1080 and 1920 × 1200. Fit mode excludes the camera area.

The target refresh rate can be 30, 60, 90 or 120 Hz. Changes take effect at the next boot. **Restore Default Display Settings** selects 1280 × 720 at 30 Hz, turns off Retina and selects software compositing.

| Mode | When to use it |
| --- | --- |
| MetalFX spatial upscaling | For example, fit mode renders at 1512 × 950 and upscales to 3024 × 1900. |
| Metal compositing with native Retina | For native text rendering. Retina doubles both dimensions at 304 dpi and is available when the result fits within 3840 × 2400. It is off by default. |
| Software compositing | Use this fallback if the custom Virtio display path for Metal and MetalFX is unavailable. That path requires macOS 27. |

### Tune GPU acceleration

Under **Display → Vulkan Draw Translation**, choose a policy before starting the VM.

| Policy | Behavior |
| --- | --- |
| **Automatic** (recommended) | Skips small regions and temporarily pauses forwarding after a slow round trip. |
| Batched (experimental) | Submits six or seven compatible filter passes together. The guest still waits for the Mac to return results. |
| All compatible draws (experimental) | Uses the 0.7.2 policy for comparison. |
| Off | Disables draw translation while leaving Metal compositing and MetalFX available. Try this if colors look wrong or the desktop stutters. |

Macmony checks supported pipelines against the software renderer and can reuse identical draw and blur results. **VK → Metal** means the Apple GPU has rendered and returned at least one `vkCmdDraw` in the current session. The indicator does not measure how much of the desktop runs on the GPU. [Batching and cache tests](docs/STATUS.md#074-batching-and-caching)

**Metal Gaussian Blur** is an experimental option for Metal and MetalFX. It offloads two filter passes for the system's frosted-glass effect. A GPU icon appears after the first successful response. **VK → Metal** takes priority once draw translation is active. [Filter tests](docs/STATUS.md#071-vulkan-effects)

Toggle **Show Window Frame Intervals** at any time to see the median and 95th percentile of recent presentation intervals. Higher values indicate longer waits. The overlay disappears when the desktop is idle. Repeated content still counts as a presentation. [Measurement method](docs/BUILD.md#frame-timing)

### Input, sound and networking

- **Keyboard and mouse.** Full screen preserves the desktop's aspect ratio and captures input. HarmonyOS receives shortcuts including ⌘Tab, ⌘Space and ⌘Q. The Mac pointer hides over the desktop. Press **⌃⌥** to release input and click the full-screen desktop to recapture it. Leaving full screen or switching focus releases input. In windowed mode, enable capture manually. Mac scrolling direction is on by default and changes immediately.
- **Audio.** **Virtual Machine → Play Audio Through Mac** uses the default Mac output device. Playback is on by default. Changes apply on the next boot. Microphone input is unavailable.
- **Offline use.** Turn off **NAT Network** before boot to remove the VM's network adapter. Simulating an unplugged cable only changes the Ethernet state inside HarmonyOS. The Linux VM can still reach the network through NAT.
- **Isolation.** Only desktop boots (`BOOT` and `SESSION`) can use NAT. Installation, verification, driver probes and self-tests have no virtual network adapter. Desktop sessions do not share the Mac home directory.

### Run diagnostics

**Check Drivers** uses an APFS clone and reads back 4,096 pixels on each of two paths, first through the driver directly and then through the HarmonyOS Vulkan loader.

For a firmware-free test, select **Instance and Tools → Page → Environment Self-Test** and choose **Run Verification**. A test VM writes data, shuts down, reads it back after boot and runs a graphics test for about ten seconds before powering off.

## Test results

The [test notes](docs/STATUS.md) describe the scope of these checks. The published summaries omit host details and replace local run identifiers with anonymous labels.

| Area | Observed result |
| --- | --- |
| [0.7.5 · Profiling](docs/STATUS.md#075-shader-cache-and-profiling) | Two offline runs retained the shader cache across a restart. Vulkan counts were available with draw translation disabled. |
| [0.7.4 · Batching](docs/STATUS.md#074-batching-and-caching) | A Metal capture showed seven passes in one command buffer. Separate runs measured transitions, pointer motion and the volume overlay on temporary clones. |
| [0.7.3 · Frame pacing](docs/STATUS.md#073-frame-pacing) | Tested automatic draw selection on clones and recorded presentation intervals in a live window. The guest can reclaim shared buffers before upscaling and presentation finish. |
| [0.7.2 · Vulkan draws](docs/STATUS.md#072-vulkan-draws) | The system renderer used GPU results from four pipeline pairs. Shutdown and an offline cold restart passed. |
| [0.7.1 · Vulkan effects](docs/STATUS.md#071-vulkan-effects) | The GPU ran Gaussian filters. Sampled output values were checked against a reference. |
| [0.7 · Metal and MetalFX](docs/STATUS.md#07-metal-and-metalfx) | Sampled composites matched pixel for pixel across two boots. The lock screen appeared in the Mac window. |
| [0.6 · Audio and display](docs/STATUS.md#06-audio-and-display) | The Mac mixer received two test tones separated by silence. Boot and shutdown were recorded at all four target refresh rates. |
| [0.5 · Sessions](docs/STATUS.md#display-and-scrolling) | Boot, save and offline cold restart passed with default settings and with Retina at 3024 × 1964, 304 dpi. |
| [HAP installation](docs/STATUS.md#05-local-saves-and-hap-installation) | Inkboard and Jidecards were imported during a session and Vela before boot. After instance signing, `bm` reported successful installation for all three. |
| [M0 · Cold boots](docs/validation/smoke.txt) | Recovered from interruption, completed four cold boots and three write/read cycles, and ran a static ARM64 ELF through `msh` with exit code 42. |
| [M1 · Graphics](docs/validation/graphics.txt) | Passed a 600-frame pixel test with upstream gralloc, two layers and delayed synchronization. |
| [M2 · Firmware](docs/validation/firmware.txt) | SHA-256 digests matched for six selected partitions. An independent cold boot verified the installation. |
| [M3 · Drivers](docs/validation/driver.txt) | Direct ICD access and the system Vulkan loader each returned 4,096 correct pixels. |
| [M3 · Desktop](docs/STATUS.md#post-setup-seeds-and-time-zones) | A post-setup seed booted to a lock screen with a clock, wallpaper and avatar. |
| [M3 · Network](docs/validation/network-0.4.txt) | DHCP, HTTPS from a HarmonyOS process and simulated Ethernet link changes passed. The NetConn probe still returned 201. |
| [Import safeguards](tests/import_errors.py) | Local tests covered the wrong model, wrong version, a truncated package, insufficient disk space and protection of an existing instance. |

**Manual checks.** Audio playback was confirmed in 0.6. In 0.5, the tester confirmed full-screen input capture, Vela launch, video playback in the built-in browser on Bilibili and YouTube, and app data surviving a restart. The automated persistence test reads back a disk marker. The app-level checks have no archived screenshots. [Scope of verification](docs/STATUS.md#scope-of-verification)

## Known limitations

Macmony does not yet translate arbitrary Vulkan shaders from third-party apps. Some icons show block artifacts. Pointer alignment during dragging, corner targeting, stuck keys, audio device switching and long sessions need further testing. The target refresh rate and compositor submission count alone cannot establish the displayed frame rate. [Open problems](docs/STATUS.md#open-issues)

## Source guide

- **Host** · [macOS window](macos/LabApp.swift) · [Virtual machine](macos/Machine.swift) · [Metal display](macos/MetalDesktop.swift) · [Vulkan translation](macos/VulkanDraws.swift)
- **Graphics** · [Software rendering](bridge/render.cpp) · [Display service](bridge/server.cpp) · [Upstream adaptations](tools/adapt.py)
- **Installation** · [Firmware download](installer/download.py) · [Instance management](installer/instance.py) · [Guest installer](installer/Install.kt) · [Package signing](installer/Sign.kt)
- **Guest** · [Linux initialization](guest/init.c) · [Driver probe](guest/runtime/probe.c) · [Isolated runs](installer/probe.py)
- **Documentation** · [Build and test guide](docs/BUILD.md) · [Validation notes](docs/validation/README.md) · [Development status](docs/STATUS.md)

## Credits and license

Macmony builds on the runtime and drivers from [NarYuki/Droidmony](https://github.com/NarYuki/Droidmony) and uses the [GNU Affero General Public License v3](LICENSE). Third-party components retain their own licenses. See the [dependency notes](docs/BUILD.md#dependencies-and-licensing) and [upstream notices](https://github.com/NarYuki/Droidmony/blob/v0.2.0/THIRD_PARTY.md).

Macmony is an independent project. Neither Huawei nor Apple sponsors or endorses it.
