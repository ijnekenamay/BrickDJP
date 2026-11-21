#!/usr/bin/env python3
import re

with open("/usr/include/libdrm/drm_mode.h", "r") as f:
    content = f.read()

# Find drm_mode_crtc struct
crtc_match = re.search(r'struct drm_mode_crtc\s*\{([^}]+)\}', content)
if crtc_match:
    print("=== drm_mode_crtc ===")
    print(crtc_match.group(1))

# Find drm_mode_mode_info struct
mode_match = re.search(r'struct drm_mode_mode_info\s*\{([^}]+)\}', content)
if mode_match:
    print("=== drm_mode_mode_info ===")
    print(mode_match.group(1))