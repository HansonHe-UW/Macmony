# Forwarding the system renderer's Vulkan work to macOS

**Design draft for the experimental branch.** This branch contains diagnostics, a synthetic frame transport trial and an offline render-pass replay tool. It does not yet forward a live HarmonyOS desktop through MoltenVK. For everyday use, stay on the default branch.

## Goal and scope

Run drawing commands from `render_service` on the Apple GPU, then give the resulting Metal texture directly to the existing compositor. Large redraws can still stall when compilation is cached but software rasterization dominates.

Third-party Vulkan clients continue to use Lavapipe. Their window surfaces become inputs to the renderer. This design covers the renderer's observed calls only. Keep it opt-in and retain the existing selected-pipeline translator until the replacement has demonstrated an end-to-end benefit.

## Evidence so far

| Measurement | Observation |
| --- | --- |
| Scripted desktop session | 1,752 guest submissions, 84 Vulkan entry points including 70 device-level calls, about 600 calls, 55 draws and 8.3 passes per submission. Page changes reached roughly 19 passes per submission. |
| Pipeline diversity | 210 shader modules and 174 observed pipeline states. 149 modules appeared during the interaction. |
| Transfers | The workload had no image-to-buffer readback, but one occurred elsewhere in the session. The five sample passes referenced roughly 0.1 MB of buffer data and 10–25 MB of texture data per pass. |
| Synthetic transport | Shared memory with acknowledgment on submission took about 0.3 ms round trip at the median. In one window test the synthetic workload presented 238–241 frames per two seconds. These are rectangles, not measured desktop frame rates. |
| Offline pixel comparisons | Host Lavapipe matched five captures. With MoltenVK, 59–112 pixels exceeded a two-level channel difference in three passes. The other two showed a 13.8% mismatch confined to the video wallpaper. None of the captures included the vendor blur effect. |
| Offline timing | For one 51-draw pass the median time to record, submit and wait was 0.39 ms on MoltenVK and 4.9 ms on four-thread native macOS Lavapipe. For a small update it was 0.21 and 0.36 ms respectively. This comparison excludes VM transport and live presentation. |

## Data path

1. The guest driver wrapper assigns object IDs, tracks bindings and records each command buffer in a bounded stream. Object creation and destruction preserve ordering.
2. At queue submission it snapshots the referenced buffer ranges and external images, deduplicates identical ranges, then publishes the stream and data in shared memory. A socket carries notifications and acknowledgments.
3. The host validates the packet, resolves object IDs and runs Vulkan commands through MoltenVK. A submission sequence identifies the resulting image. Limit outstanding submissions to two and prevent reuse of any data slot or texture while it is in flight.
4. The guest associates each released display buffer with its submission sequence. The compositor waits for the matching producer to finish, then samples the Metal texture exported through `VK_EXT_metal_objects`. Other layers such as the pointer use the existing path.
5. Keep guest-visible synchronization consistent with actual completion. A submission acknowledgment alone must not authorize early CPU reads, signal completion to a readback client or permit reuse of live resources.

The current VM lacks the full host and guest integration used by Venus. A small custom stream lets the wrapper reuse the existing HarmonyOS adaptation. MoltenVK already handles the sampled descriptor arrays, input attachments and video formats in offline replay. A distributable build still needs a pinned, verified library and license notices.

## Command coverage

The following groups reflect one session. They are an inventory, not a complete Vulkan implementation.

### Encode commands

`vkBeginCommandBuffer`, `vkEndCommandBuffer`, `vkResetCommandBuffer`, `vkCmdBeginRenderPass`, `vkCmdEndRenderPass`, `vkCmdBindPipeline`, `vkCmdBindVertexBuffers`, `vkCmdBindIndexBuffer`, `vkCmdBindDescriptorSets`, `vkCmdPushConstants`, `vkCmdSetViewport`, `vkCmdSetScissor`, `vkCmdDraw`, `vkCmdDrawIndexed`, `vkCmdClearAttachments`, `vkCmdPipelineBarrier`, `vkCmdCopyBufferToImage`, `vkCmdCopyImage`, `vkCmdBlitImage`, `vkCmdCopyImageToBuffer` and `vkCmdDrawImageEffectHUAWEI`.

### Track corresponding objects

Track these calls on both sides while shadow rendering is enabled.

- `vkCreateBuffer`, `vkDestroyBuffer`, `vkCreateImage`, `vkDestroyImage`, `vkCreateImageView`, `vkDestroyImageView`, `vkCreateSampler` and `vkCreateSamplerYcbcrConversion`.
- `vkCreateRenderPass`, `vkCreateFramebuffer`, `vkDestroyFramebuffer`, `vkCreateDescriptorSetLayout`, `vkDestroyDescriptorSetLayout`, `vkCreatePipelineLayout`, `vkCreateDescriptorPool`, `vkDestroyDescriptorPool`, `vkAllocateDescriptorSets`, `vkFreeDescriptorSets` and `vkUpdateDescriptorSets`.
- `vkCreateCommandPool`, `vkAllocateCommandBuffers`, `vkFreeCommandBuffers`, `vkBindImageMemory` and `vkBindImageMemory2`. Image bindings identify external storage.
- `vkCreateShaderModule`, `vkDestroyShaderModule` and `vkCreateGraphicsPipelines`. Once guest rasterization is disabled, the guest can use local proxy handles and let the host compile the pipelines.

### Keep guest memory management local

`vkAllocateMemory`, `vkFreeMemory`, `vkMapMemory`, `vkUnmapMemory`, `vkBindBufferMemory`, `vkGetBufferMemoryRequirements`, `vkGetImageMemoryRequirements`, `vkGetNativeBufferPropertiesOHOS`, `vkCreatePipelineCache`, `vkCreateSemaphore` and `vkDestroySemaphore`.

### Coordinate submission and synchronization

`vkQueueSubmit`, `vkGetDeviceQueue2`, `vkWaitSemaphoresKHR`, `vkGetSemaphoreCounterValueKHR`, `vkGetSemaphoreFdKHR`, `vkImportSemaphoreFdKHR` and `vkQueueSignalReleaseImageOHOS`.

### Answer locally

Keep `vkGetRenderAreaGranularity`, `vkQueryHpsEffectTypeHUAWEI`, `vkGetBlurImageSizeHUAWEI`, `vkSetFrontWindowStatusHUAWEI` and the 14 instance-level entry points local. Validate the guest's advertised capabilities against the host. Offline replay used D32F_S8 where D24S8 was unavailable.

## Resources and synchronization

| Resource | Handling |
| --- | --- |
| Vertex, index, uniform and upload buffers | Copy only referenced ranges. Reuse a range within the same submission. |
| Host-rendered images | Keep offscreen caches and glyph atlases resident. Reconstruct their contents through forwarded commands. |
| External inputs | Initially upload each sampled input once per frame. Check how producers signal changes before skipping uploads. A full window can cost 5.7 MB and the two-plane video frame about 9.7 MB. |
| Display targets | Publish a texture and sequence number. Track lifetime across buffer destruction and reuse. |
| Readback | Wait for completion and return actual pixels before exposing the data to the guest. Test screenshots, recording and direct readers of external buffers. |

Track descriptor writes and transmit changed bindings. Arrays can exceed 48 entries and layouts can exceed 16 bindings. Use bounded variable-length records. Reuse image views, framebuffers and compiled pipelines when their complete descriptions match. Normalize invalid zero-stride decorations as in [the existing adapter](../bridge/spirv.hpp). Measure first-use compilation separately from warm replay.

## Special cases

- **Vendor blur.** Encode the image effect and parameters explicitly. Current captures skip these passes. Extend capture and compare before enabling replacement.
- **Render-pass extension.** Captures contain private structure type `0x7ffffff8`. Determine its semantics before relying on the replay tool's current behavior of ignoring it.
- **Video wallpaper.** The two-plane input shows driver-dependent color conversion, with peak channel differences of 51 in replay. Decide whether to match the reference conversion or document an accepted tolerance.
- **Input attachments.** Preserve the general layout and self-dependency used when the renderer samples its own color attachment.

## Failure handling and isolation

Guest command data and shader modules are untrusted. Validate every ID, range, count, allocation size and lifetime before decoding. Guest-reported process names are not an authentication boundary. Keep forwarding off by default. Isolate compilation and execution in a sandboxed helper with no general filesystem or network access before distribution.

During shadow rendering, stop forwarding on a mismatch and keep the software output. Once the guest no longer owns complete pipeline state, unsupported commands or device loss require a controlled session restart. Record a fallback flag so the next launch uses software rendering.

## Milestones

| Stage | Acceptance criterion |
| --- | --- |
| 0. Establish prerequisites | Determine external buffer update behavior, private extension semantics, usable shared memory size and direct Metal texture access. |
| 1. Shadow forwarding | Render the same live stream offscreen on the Mac while Lavapipe remains visible. Compare pixels and record timing across the scripted workload. |
| 2. Present host output | Switch the visible source between host and guest, check frame ordering, screenshots and recording. |
| 3. Eliminate duplicate rasterization | Run the workload with guest rasterization disabled. Measure slow intervals, idle CPU time, readback and restart recovery. |
| 4. Expand coverage | Validate blur, reduce unnecessary uploads, persist pipeline caches and test external application surfaces. |
| 5. Prepare for distribution | Test helper termination and fallback, verify the bundled dependency, and validate a clean checkout and longer sessions. |

## Reproduction and privacy

The diagnostic entry points are [work-test](../tools/work-test.sh), [usage analysis](../tests/perf/usagesum.py) and [offline replay](../tools/pass-replay.sh). The synthetic trial uses `HR_FRAME_TRIAL=1`. This branch can retain shader binaries with `HR_VK_USAGE=2` and capture images, buffers and commands with `HR_PASS_CAPTURE=1`. Use disposable, offline test instances only. Never upload raw captures, shader code, logs, application content or instance disks.

Open decisions include the isolation boundary, color tolerance, dependency packaging, when to retire the selected-pipeline path, and whether measured gains after stage 3 justify further work.
