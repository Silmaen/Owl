/**
 * @file stb_image_implem.cpp
 * @author Silmaen
 * @date 10/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

// GCC 15 miscompiles the flat HDR scanline loop of stb_image at -O2 and above (later rows read as black).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("no-expensive-optimizations")
#endif
// No GIF reader: no asset uses one and its decoder has unfixed heap overflows (CVE-2026-5185, CVE-2026-5313).
#define STBI_NO_GIF
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
