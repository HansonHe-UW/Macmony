// The length of a picture's rows on the software driver.
//
// Upstream tells its GPU driver how a shared buffer is laid out (VK_EXT_image_drm_format_modifier:
// row length and where each plane begins). Mesa's lavapipe offers that extension only with
// /dev/udmabuf, which this kernel does not have. Here a buffer is imported as host memory into a
// linear image, and the driver reads it by its own rule, whatever the allocator meant:
//
//   Mesa 25.1.9, llvmpipe_texture_layout: width rounded up to 4 pixels, the row then rounded up to
//   the cache line, which Mesa takes as sizeof(void*) on arm64; a plane is rounded up to 4 rows.
//   lvp_image.c: each plane is then rounded up to 64 bytes, and the next plane follows it.
//
// So the allocator lays buffers out by the same rule. With upstream's rows (multiples of 256 bytes
// for video, of 64 or 256 for the rest) every picture whose width did not happen to fit was read
// sheared: the 3120 wide boot film and wallpaper, icons.
#pragma once
static inline u32 hr_row(u32 w,u32 bpp){ return (((w+3)&~3u)*bpp+7)&~7u; }
static inline u32 hr_rows(u32 h){ return (h+3)&~3u; }
// Where the driver looks for the second plane of a two-plane picture.
static inline u64 hr_second(u32 row,u32 h){ return ((u64)row*hr_rows(h)+63)&~63ull; }
// Room for both planes as the driver counts them, and as HarmonyOS' video driver does (rows * even height * 3/2).
static inline u64 hr_two_planes(u32 row,u32 h){ u64 a=hr_second(row,h)+(((u64)row*hr_rows((h+1)/2)+63)&~63ull),b=(u64)row*((h+1)&~1u)*3/2; return a>b?a:b; }
