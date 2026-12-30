# Reading the validation summaries

These files contain selected observations from development builds. The [test results](../STATUS.md) explain what each check establishes.

## Privacy and reproducibility

- Anonymous sample labels replace local session and capture identifiers. Hardware names are generalized. UI observations have been translated from Simplified Chinese.
- The [network example](network-0.4.txt) uses documentation addresses and their corresponding little-endian integers. The [cold-boot example](smoke.txt) uses substitute disk markers. Equal markers still match across writes and reads.
- Elapsed times, pixel comparisons and pass or fail outcomes are unchanged. Keep original logs, account data, screenshots, VM disks and GPU captures private.

Run these offline checks from the repository root. They verify the consistency of the published examples without starting a VM or contacting a network service.

~~~sh
python3 -B tests/check_report.py
python3 -B tests/check_driver.py
python3 -B tests/check_network.py docs/validation/network-0.4.txt
~~~

## What the tests measure

The [0.7.4 results](batch-0.7.4.txt) separate pixel comparisons, use of GPU output, submission intervals in headless tests and live window data. Headless submissions cannot establish the displayed frame rate.

**M0** ran four cold boots in an isolated ARM64 Linux guest. A static ELF executed through `msh` returned the expected exit code of 42. This test covers the Linux runtime. HarmonyOS desktop startup has its own [boot check](boot-0.3.txt). The [interruption sample](interrupt.txt) comes from a deliberately stopped test VM.

**M1** used a Lavapipe compute shader to render 636 × 360 pixels per frame with 16 bytes of row padding. The display path scaled each image to 1280 × 720. Two processes alternated buffers. The test delayed frame 151 and added a second layer on frames 201 through 400. The CPU checked pixels, padding, buffer order and file descriptor counts. The [graphics test](graphics.txt) covered 137,376,000 source pixels across 600 frames.

M1 used software rendering and guest-side completion notifications. It did not measure Apple GPU rendering or the number of distinct frames shown on the Mac display. The test used `eventfd` for notification only.
