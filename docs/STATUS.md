# Macmony test results

This page separates automated checks from manual observations. The [validation summaries](validation/README.md) use anonymous sample labels. Raw logs, screenshots, VM disks and GPU captures stay outside the repository. See [Building and testing Macmony](BUILD.md) to reproduce the checks.

## 0.7.5 Shader cache and profiling

Two offline runs used the same retained test clone. The first run's last cache sample and the second run's first sample both reported 101 files and 2,728 KiB. This is evidence of persistence across a clean restart. It does not measure individual shader cache hits.

With draw translation disabled, both runs reported Vulkan counters, shader fingerprints and pipeline descriptions. The input script completed in both runs. The workloads produced different draw counts, so these samples do not establish a speedup. Submission gaps include idle time. The timing tools now include intervals of 400 ms or more and flag missing frame records.

[Sanitized checks](validation/profiling-0.7.5.txt) · [Reproduction instructions](BUILD.md#desktop-shader-cache-and-profiling)

## 0.7.4 Batching and caching

**Automatic mode remains the default.** Batch mode reduces round trips for specific filters, but some transitions still stall. General Vulkan acceleration for third-party apps remains unfinished.

| Check | Result |
| --- | --- |
| [Per-pass comparison](validation/batch-0.7.4.txt#L3-L27) | In an early linear sampling test, 125 of 128 batches had at least one channel off by more than two levels. After the sampling and texture reuse fixes, two cold boots each checked the first 128 batches. None of the 1,654 passes exceeded the same tolerance. |
| [GPU output](validation/batch-0.7.4.txt#L28-L58) | The system renderer combined six or seven compatible filter passes in one Metal submission. The guest received the results. Both save and cold-boot marker checks passed. |
| [Submission intervals](validation/batch-0.7.4.txt#L59-L115) | During the volume overlay test, P95 ranged from 17.5 to 18.3 ms in four automatic runs and from 17.9 to 26.7 ms in three batched runs. These headless tests cannot establish window frame rates or scrolling and dragging performance. |
| [Pipeline coverage](validation/batch-0.7.4.txt#L116-L121) | The five most frequent shader pairs in one sample accounted for 12,112 of 24,576 draw calls. All five were outside the translator's supported set. Call counts alone do not measure rendering time or the number of pixels affected. |

## 0.7.3 Frame pacing

Automatic mode skips small regions and pauses forwarding after a slow round trip. The [guest submission test](validation/pacing-0.7.3.txt) and the [window presentation test](validation/window-0.7.3.txt) measure different stages. Their timings cannot be combined into a single frame rate.

## 0.7.2 Vulkan draws

The system renderer used results returned by the Apple GPU for four pipeline pairs. Both offline cold boots recorded GPU draws. The saved disk marker survived a restart. [Draw evidence](validation/draw-0.7.2.txt)

## 0.7.1 Vulkan effects

The Apple GPU handled horizontal and vertical Gaussian filters for the system's frosted-glass effect. The diagnostic compared selected output values with a reference. This check covers only the filtering stage. [Filter results](validation/vulkan-0.7.1.txt)

## 0.7 Metal and MetalFX

Sampled composites matched pixel for pixel across two boots. Window presentation and offscreen captures were recorded separately. This milestone covers composition and upscaling. [Compositor results](validation/metal-0.7.txt)

## 0.6 Audio and display

The Mac mixer received two tones separated by silence. All four target refresh rates have boot and shutdown records. A tester also confirmed audible playback. Microphone input is unavailable. [Audio and display checks](validation/desktop-0.6.txt)

## 0.5 Local saves and HAP installation

A clean shutdown saved the instance. An offline cold boot read back the disk marker. Automated checks also covered rejection of an invalid disk and retention of two save generations. [Persistence checks](validation/persistence-0.5.txt)

HarmonyOS rejected the original packages for three test apps. After Macmony signed each package with the instance key, the package manager reported successful installation. Tests included selection before boot and import during a session. Features tied to the original signing certificate may still fail. [Package results](validation/packages-0.5.txt)

## Display and scrolling

Default and Retina configurations both completed startup, save and offline restart. Session records include a scroll direction change. Pointer alignment after scaling and during sustained window drags still needs testing. [Session results](validation/sessions-0.5.txt)

## Post-setup seeds and time zones

A tester observed the lock screen after booting a local post-setup seed. The user must unlock it manually. Account screens are excluded from the repository. The guest reads the Mac time zone at startup. Restart the session to pick up changes. [Preview seeds and saves](BUILD.md#preview-seeds-and-local-saves)

## Desktop networking

Tests covered the DHCP lease, both network state files, an HTTPS request from a HarmonyOS process, and simulated Ethernet link changes. The NetConn probe returned 201, so it could not confirm the system's default network. The public example uses substitute addresses. [Networking results](validation/network-0.4.txt)

## Baseline checks

| Check | Result |
| --- | --- |
| [Cold boots](validation/smoke.txt) | Recovered from an interruption and passed four cold boots and three disk readback cycles. |
| [Software graphics](validation/graphics.txt) | Passed a 600-frame pixel test with layer composition and delayed synchronization. |
| [Firmware installation](validation/firmware.txt) | Digests matched for six selected partitions. A separate cold boot verified the installation. |
| [Driver readback](validation/driver.txt) | Direct driver access and the system Vulkan loader each returned 4,096 correct pixels. |
| [Desktop startup](validation/boot-0.3.txt) | The guest reported boot completion and a clean shutdown. |

## Scope of verification

A tester confirmed full screen, keyboard and mouse capture, audio playback, and app data surviving a restart. Automated persistence checks read back a disk marker only. Completing the setup wizard does not prove activation by the vendor.

## Open issues

- Some icons show block artifacts. Colored blocks occasionally appear around windows.
- Software rendering still handles most draws. Some interactions stall.
- Dragging accuracy, corner targeting, stuck keys, audio device switching and long sessions need more testing.
- The default network state, app-specific shaders and features that depend on original signatures remain only partially tested.
