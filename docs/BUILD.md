# Building and testing Macmony

Run these commands from the repository root on an Apple Silicon Mac. The application and its data directory use the name `HarmonyRunner` for compatibility with existing saves. The repository contains source code and [sanitized test summaries](validation/README.md). Prepare firmware, instance disks and signing keys locally.

## Requirements

| Component | What to prepare |
| --- | --- |
| Host | An APFS volume and the Xcode tools. Vulkan draw translation requires macOS 27 and its SDK. With translation disabled, the app targets macOS 14 or later. Metal desktop compositing still requires the custom Virtio device available on macOS 27. |
| Guest kernel | The default is the ARM64 LinuxKit kernel bundled with Docker Desktop. The Docker service can stay stopped. Set `HR_KERNEL` to use a compatible kernel instead. |
| Build tools | Git, Python 3.11 or newer, pip, curl, make, Android SDK `mke2fs` and either `rust-lld` or the Android NDK's `ld.lld`. Set `GLSLANG` to the path of `glslangValidator` to override the SDK default. |
| Installer and video | Android Studio's JBR 21 and Kotlin compiler, plus Homebrew LLVM. Check the paths in the [Kotlin build](../tools/kotlin.sh) and [video decoder build](../tools/codec.sh). |
| Storage | Allow at least 38 GB for installation and roughly 12 GB more for the firmware download. |

A replacement kernel needs 4 KiB pages, ext4, DRM Virtio GPU and Virtio support for block devices, consoles, sockets and file sharing. Networked desktop sessions also require Virtio networking and kernel DHCP.

## Build the app

~~~sh
bash tools/prepare-cross.sh
./tools/bootstrap.sh --installer
~~~

The first command prepares the pinned SPIRV-Cross dependency. The second fetches build dependencies, compiles the drivers, runtime and installer, and signs `build/HarmonyRunner.app` locally. Firmware is a separate download.

To build without Vulkan draw translation, skip the first command and run `HR_DRAW=0 ./tools/bootstrap.sh --installer`. Use the same setting when rebuilding the guest and host.

You can run the following checks before installing firmware. The first command deliberately interrupts an isolated test VM, then checks cold starts, disk persistence and graphics. The second exercises the installer's error handling.

~~~sh
./build/smoke-runner --interrupt --graphics
python3 -B tests/import_errors.py
~~~

## Install firmware

Macmony currently targets the full HarmonyOS 7.0.0.105 SP10 package for MateBook Pro (HAD-W24). Use firmware and application packages you have permission to use. Choose one of the following sources.

**Download the supported package**

~~~sh
python3 installer/instance.py --online
~~~

**Import an existing package**

~~~sh
python3 installer/instance.py --local "/path/to/update_full_base.zip"
~~~

The host stages a read-only copy for an installer VM with no network adapter. A separate cold boot verifies the result before registration. The installer protects an existing registered instance. Partition digests check the input and installed contents. They cannot independently establish the authenticity of the firmware signature.

**Verify the instance and launch the app**

~~~sh
python3 installer/instance.py --verify
python3 installer/probe.py
open build/HarmonyRunner.app
~~~

For a first test, disable **NAT Network**, leave **Keep Changes** unchecked and press **⌘R**. The app uses Simplified Chinese. See the [toolbar reference](../README.md#run-macmony) for English labels.

> [!IMPORTANT]
> Installation, verification, driver probes and self-tests run without a virtual network adapter. An online desktop may send instance identifiers to vendor services. Avoid personal accounts and personal information. To work offline, disable NAT before boot. Simulating an unplugged cable only changes the Ethernet state inside HarmonyOS.

## Preview seeds and local saves

You can boot directly from the installation disk. To prepare a reusable copy with system apps initialized, close other sessions and run the optional warm-up step. It may use the network.

~~~sh
python3 installer/warmup.py
~~~

A temporary session clones the first available matching source in this order.

1. A local post-setup seed, if you have created one.
2. The warm-up cache.
3. The original installation.

The warm-up script does not create a post-setup seed. Ending a temporary session discards its changes. To keep changes, enable **Keep Changes** before starting, then choose **Shut Down and Save** and wait for confirmation.

Seeds and saved instances can contain account data. Keep them private. Import only trusted HAP packages. If HarmonyOS rejects the original, Macmony signs a temporary copy with the instance key and retries once. Features tied to the original certificate may fail.

## Vulkan draw translation

Select Metal or MetalFX before boot and choose a policy in **Display → Vulkan Draw Translation**. Automatic mode skips small regions. Batch mode combines compatible filter passes. If colors look wrong or the desktop stalls, try disabling draw translation while leaving Metal compositing enabled.

| `HR_DRAW_MODE` | Command-line test policy |
| --- | --- |
| `0` | Disable draw translation |
| `1` | Try all compatible draws |
| `2` | Compare individual draws without replacing the guest result |
| `3` | Select draws automatically |
| `4` | Batch compatible filter passes (experimental) |
| `5` | Compare every stage of each batch |

The [guest driver](../bridge/vk_draw.hpp) tracks draw state. The [Mac host](../macos/VulkanDraws.swift) checks the supported shader pairs and resource bounds before invoking the [translator](../macos/TranslateStage.cpp). The **VK → Metal** indicator confirms that the guest received at least one draw result from the GPU. It does not measure GPU coverage across the desktop.

## Frame timing

Toggle **Display → Show Window Frame Intervals** to see the median and 95th percentile of recent presentation intervals. Idle periods and repeated content affect these readings.

The optional headless diagnostic below needs a local post-setup test seed. It simulates pointer movement and a volume overlay on a temporary clone with networking disabled. Substitute the log path printed by the test. The last two commands restore the normal runtime and app.

~~~sh
HR_PACE_TEST=1 HR_HUD_TEST=1 HR_VK_STATS=1 ./tools/runtime-root.sh
bash tools/pace-test.sh
HR_DRAW_MODE=3 HR_VK_EFFECTS=1 HR_HUD_TEST=1 ./build/pace-test
python3 -B tests/check_pacing.py "/path/to/pace.log"
./tools/runtime-root.sh
./tools/app.sh
~~~

The [analysis script](../tests/check_pacing.py) measures guest submissions. Scene content varies between runs, and submission intervals cannot establish the displayed frame rate. See the [timing results and limitations](STATUS.md#074-batching-and-caching).

## Desktop shader cache and profiling

Version 0.7.5 enables Mesa's compiled shader cache for desktop sessions. The guest verifies the cache directory owner, type and private permissions before use. An unsafe or inaccessible directory leaves caching disabled. Installation and probe VMs retain their original behavior. A saved instance can reuse compiled code after a clean shutdown. A new temporary clone only inherits the cache present in its source disk. Changing the CPU profile can require recompilation. Set `HR_SHADER_CACHE=0` before launch for an uncached comparison. The main build has no cache deletion command.

### Reproduce a scripted run

Use a disposable, passwordless test seed that has already completed setup. Close other sessions first. The [workload tool](../tests/Workload.swift) drives an offline test clone at 1512 × 950 and 160 dpi. It sends clicks for unlock and Settings, then two rounds of dragging, scrolling and page changes. Step markers confirm that the input sequence ran. They cannot verify what appeared on the screen.

~~~sh
bash tools/work-test.sh
HR_PROF=1 HR_HZ=120 ./build/work-test
~~~

By default the test removes its clone at the end and prints the location of the private log. To compare two boots of the same test disk, use an empty private directory outside the instance store. Both commands below write to that test directory. Keep it private, including after the test.

~~~sh
trial=$(mktemp -d)
HR_WORK_DISK="$trial" HR_VK_USAGE=1 HR_DRAW_MODE=0 HR_HZ=120 ./build/work-test
HR_WORK_DISK="$trial" HR_VK_USAGE=1 HR_DRAW_MODE=0 HR_HZ=120 ./build/work-test
~~~

The tool checks a local disk marker before reopening a retained clone. To use an existing test disk as a read-only source, set `HR_WORK_FROM` to its containing directory and choose a new destination. Never point `HR_WORK_DISK` at a real instance or seed.

| Option | Effect |
| --- | --- |
| `HR_PROF=1` | Enables guest submission timestamps, periodic thread CPU accounting and sampled program locations. Keep logs local because they can include process names and module offsets. |
| `HR_VK_USAGE=1` | Enables profiling plus Vulkan call counts, shader fingerprints, pipeline descriptions and draw counts. Requires the Vulkan wrapper to be built. Collection works with draw translation off. The main build does not export shader binaries or capture render passes. |
| `HR_WORKERS` | Requests 1–6 software raster threads. The default is four, capped at one below the guest CPU count. |

### Read the results

Replace the example filename with a log from the preceding run. Use a run with `HR_VK_USAGE=1` for the last command.

~~~sh
python3 -B tests/perf/worksum.py "/path/to/work.log"
python3 -B tests/perf/gapsum.py "/path/to/work.log"
python3 -B tests/perf/execsum.py "/path/to/work.log"
python3 -B tests/perf/usagesum.py "/path/to/work.log"
~~~

- Submission intervals include idle time. The summaries count gaps of 50 ms and longer, including gaps of 400 ms and longer. They assign a complete interval to the step in which its next frame arrived. Missing frame numbers trigger a warning and the incomplete interval is excluded.
- The gap report estimates renderer load from 50 ms CPU samples. The execution report estimates time from 2 ms wall-clock samples on the most frequently sampled thread. It filters repeated locations and cannot establish exact CPU time.
- Vulkan counters arrive in periodic snapshots. Per-step attribution uses the approximate interval midpoint. Fingerprints group modules for statistics only. Keep pipeline and shader counts separate from timing results.
- To run the cache and report regressions locally, use the commands below. Neither requires a VM.

~~~sh
clang -std=c11 -Wall -Wextra -Werror -Iguest/runtime tests/shader_cache.c -o build/shader-cache-test
./build/shader-cache-test
python3 -B tests/perf/test_reports.py
~~~

## Dependencies and licensing

- The runtime and drivers build on [Droidmony v0.2.0](https://github.com/NarYuki/Droidmony/tree/v0.2.0). The [bootstrap script](../tools/bootstrap.sh) verifies the upstream commits. The [adaptation script](../tools/adapt.py) checks the patched files.
- Graphics dependencies include Vulkan-Headers, Mesa Lavapipe and SPIRV-Cross. See the [package lock](../tools/mesa.lock) and [translator setup](../tools/prepare-cross.sh).
- Macmony uses [AGPL-3.0](../LICENSE). Third-party components retain their own licenses. See the [upstream notices](https://github.com/NarYuki/Droidmony/blob/v0.2.0/THIRD_PARTY.md).

## Sharing test results

Include reproduction steps, expected and observed behavior, and a short sanitized excerpt. Keep full diagnostics local. Remove account information, host paths, device and session identifiers, network addresses and exact timestamps. Do not publish instance disks, signing keys, raw logs, screenshots, frame dumps or GPU captures.
