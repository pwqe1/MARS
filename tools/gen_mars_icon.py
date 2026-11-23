"""Generates MARS logo assets in assets/ (.ico, .png, .jpg, .jpeg)."""

import math
import os
import struct
import subprocess
import sys
import zlib

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(TOOLS_DIR)
ASSETS_DIR = os.path.join(ROOT_DIR, "assets")
ICO_PATH = os.path.join(ASSETS_DIR, "mars_logo.ico")
PNG_PATH = os.path.join(ASSETS_DIR, "mars_logo.png")
JPG_PATH = os.path.join(ASSETS_DIR, "mars_logo.jpg")
JPEG_PATH = os.path.join(ASSETS_DIR, "mars_logo.jpeg")

# MARS Violet Palette (#C4B5FD -> #8B5CF6 -> #5B21B6) on Obsidian (#07070D)
LIGHT_RGB = (196.0 / 255.0, 181.0 / 255.0, 253.0 / 255.0)
ACC_RGB   = (139.0 / 255.0,  92.0 / 255.0, 246.0 / 255.0)
DARK_RGB  = ( 91.0 / 255.0,  33.0 / 255.0, 182.0 / 255.0)
VOID_RGB  = (  7.0 / 255.0,   7.0 / 255.0,  13.0 / 255.0)

COS25 = math.cos(math.radians(25.0))
SIN25 = math.sin(math.radians(25.0))


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else (hi if v > hi else v)


def mix_rgb(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)


def blend_over(dst, src_rgb, src_a):
    sr, sg, sb = src_rgb
    dr, dg, db, da = dst
    inv = 1.0 - src_a
    out_a = src_a + da * inv
    if out_a <= 1e-6:
        return (0.0, 0.0, 0.0, 0.0)
    out_r = (sr * src_a + dr * da * inv) / out_a
    out_g = (sg * src_a + dg * da * inv) / out_a
    out_b = (sb * src_a + db * da * inv) / out_a
    return (out_r, out_g, out_b, out_a)


def round_box_sdf(px, py, cx, cy, hw, hh, r):
    qx = abs(px - cx) - (hw - r)
    qy = abs(py - cy) - (hh - r)
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r


def eval_b1_pixel(px, py, size):
    # Convert pixel space [0..size] to 64x64 viewBox inside obsidian squircle tile
    px_scale = 64.0 / size

    # 1. Obsidian rounded tile container (#07070D + crisp violet border)
    d_box = round_box_sdf(px, py, size * 0.5, size * 0.5, size * 0.465, size * 0.465, size * 0.21)
    aa = 0.85
    box_fill_a = clamp(0.5 - d_box / aa)
    if box_fill_a <= 0.001:
        return (0, 0, 0, 0)

    col = (VOID_RGB[0], VOID_RGB[1], VOID_RGB[2], box_fill_a)
    border_w = max(1.0, size * 0.032)
    border_a = clamp(1.0 - abs(d_box + border_w * 0.35) / max(0.8, border_w * 0.65)) * 0.65
    if border_a > 0.001:
        col = blend_over(col, mix_rgb(ACC_RGB, LIGHT_RGB, 0.3), border_a)

    # Map into 64x64 artwork space with breathing margin (0.84x scale centered)
    u = ((px / size) - 0.5) / 0.84 * 64.0 + 32.0
    v = ((py / size) - 0.5) / 0.84 * 64.0 + 32.0
    blur = 1.15 * px_scale / 0.84

    # Soft subtle purple nebula glow behind crescent
    g_glow = clamp(1.0 - math.hypot(u - 30.0, v - 34.0) / 28.0)
    if g_glow > 0.0:
        col = blend_over(col, ACC_RGB, (g_glow * g_glow) * 0.24 * box_fill_a)

    # 2. Crescent planet outer sphere (31, 33, r=20)
    d_planet = math.hypot(u - 31.0, v - 33.0) - 20.0
    pa = clamp(0.5 - d_planet / blur)
    if pa > 0.001:
        gt = clamp(((u - 11.0) + (v - 13.0)) / 68.0)
        p_rgb = mix_rgb(LIGHT_RGB, ACC_RGB, clamp(gt / 0.62)) if gt < 0.62 else mix_rgb(ACC_RGB, DARK_RGB, (gt - 0.62) / 0.38)
        col = blend_over(col, p_rgb, pa)

    # 3. Eclipsed dark shadow core (34.5, 29.5, r=15.8)
    d_void = math.hypot(u - 34.5, v - 29.5) - 15.8
    va = clamp(0.5 - d_void / blur)
    if va > 0.001:
        col = blend_over(col, VOID_RGB, va)
    rim_a = clamp(1.0 - abs(d_void) / (0.85 * blur)) * 0.38
    if rim_a > 0.001:
        col = blend_over(col, ACC_RGB, rim_a)

    # 4. Back full tilted ellipse ring (32, 32, rx=27, ry=9, rot=-25 deg)
    dx, dy = u - 32.0, v - 32.0
    rxp = dx * COS25 - dy * SIN25
    ryp = dx * SIN25 + dy * COS25
    q = math.hypot(rxp / 27.0, ryp / 9.0)
    grad = math.hypot(rxp / (27.0 * 27.0), ryp / (9.0 * 9.0))
    edist = abs(q - 1.0) / max(grad, 1e-5)

    back_a = clamp(1.20 * (px_scale / 0.84 + 1.0) * 0.65 + (1.2 - edist) / blur) * 0.45
    back_a = clamp(1.0 - (edist - 1.2) / blur) * 0.45
    if back_a > 0.001:
        col = blend_over(col, ACC_RGB, back_a)

    # 5. Foreground bright orbit arc (lower sweep clamped cleanly with round caps)
    a_rad, b_rad = 27.0, 9.0
    t_min, t_max = 0.09, math.pi - 0.09
    if ryp >= 0.0:
        t = clamp(math.atan2(ryp / b_rad, rxp / a_rad), t_min, t_max)
    else:
        t = t_min if rxp >= 0.0 else t_max
    for _ in range(4):
        ct, st = math.cos(t), math.sin(t)
        ex, ey = a_rad * ct, b_rad * st
        qx, qy = ex - rxp, ey - ryp
        dx_t, dy_t = -a_rad * st, b_rad * ct
        ddx_t, ddy_t = -ex, -ey
        num = qx * dx_t + qy * dy_t
        den = dx_t * dx_t + dy_t * dy_t + qx * ddx_t + qy * ddy_t
        if abs(den) > 1e-6:
            t = clamp(t - num / den, t_min, t_max)
    arc_d = math.hypot(rxp - a_rad * math.cos(t), ryp - b_rad * math.sin(t))
    arc_half = 1.80 + max(0.0, (1.4 - size / 48.0) * 0.55)
    front_a = clamp(1.0 - (arc_d - arc_half) / blur)
    if front_a > 0.001:
        col = blend_over(col, LIGHT_RGB, front_a)

    # 6. Upper-left moon dot (13.8, 16.8, r=2.25)
    d_moon = math.hypot(u - 13.8, v - 16.8) - 2.25
    ma = clamp(0.5 - d_moon / blur)
    if ma > 0.001:
        col = blend_over(col, LIGHT_RGB, ma)

    # 7. Crisp White 4-point nova star at (47, 17, arm=9.2)
    sx = abs(u - 47.0) / 9.2
    sy = abs(v - 17.0) / 9.2
    if sx <= 1.25 and sy <= 1.25:
        f_star = (sx ** 0.56) + (sy ** 0.56)
        # Convert algebraic value near 1.0 to approximate pixel SDF using smooth scaling
        d_star = (f_star - 1.0) * 8.0
        sa = clamp(0.5 - d_star / blur)
        if sa > 0.001:
            col = blend_over(col, (1.0, 1.0, 1.0), sa)

    return (
        int(clamp(col[0]) * 255.0 + 0.5),
        int(clamp(col[1]) * 255.0 + 0.5),
        int(clamp(col[2]) * 255.0 + 0.5),
        int(clamp(col[3]) * 255.0 + 0.5),
    )


def render_rgba_pixels(size):
    ss = 3 if size <= 48 else 2
    inv_ss = 1.0 / ss
    inv_cnt = 1.0 / (ss * ss)
    out = bytearray(size * size * 4)
    idx = 0
    for y in range(size):
        for x in range(size):
            r_acc = g_acc = b_acc = a_acc = 0.0
            for sy in range(ss):
                py = y + (sy + 0.5) * inv_ss
                for sx in range(ss):
                    px = x + (sx + 0.5) * inv_ss
                    r, g, b, a = eval_b1_pixel(px, py, float(size))
                    # Premultiply during subpixel filter so halo doesn't darken edges
                    af = a / 255.0
                    r_acc += r * af
                    g_acc += g * af
                    b_acc += b * af
                    a_acc += a
            a_avg = a_acc * inv_cnt
            if a_avg > 0.5:
                inv_a = 255.0 / a_avg
                out[idx]     = min(255, int(r_acc * inv_cnt * inv_a + 0.5))
                out[idx + 1] = min(255, int(g_acc * inv_cnt * inv_a + 0.5))
                out[idx + 2] = min(255, int(b_acc * inv_cnt * inv_a + 0.5))
                out[idx + 3] = min(255, int(a_avg + 0.5))
            idx += 4
    return bytes(out)


def encode_png(size, rgba):
    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    raw = bytearray()
    stride = size * 4
    for y in range(size):
        raw.append(0)
        raw.extend(rgba[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), 9)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def encode_bmp_dib(size, rgba):
    # Standard 32-bit BGRA bottom-up BITMAPINFOHEADER + 1-bpp AND mask for <= 48px icons
    header = struct.pack("<IIIHHIIIIII", 40, size, size * 2, 1, 32, 0, size * size * 4, 0, 0, 0, 0)
    xor_bits = bytearray(size * size * 4)
    dst = 0
    for y in range(size - 1, -1, -1):
        row = y * size * 4
        for x in range(size):
            r = rgba[row + x * 4 + 0]
            g = rgba[row + x * 4 + 1]
            b = rgba[row + x * 4 + 2]
            a = rgba[row + x * 4 + 3]
            xor_bits[dst]     = b
            xor_bits[dst + 1] = g
            xor_bits[dst + 2] = r
            xor_bits[dst + 3] = a
            dst += 4
    and_stride = ((size + 31) // 32) * 4
    and_bits = bytes(and_stride * size)
    return header + bytes(xor_bits) + and_bits


def composite_over_obsidian(rgba, bg=(7, 7, 13)):
    out = bytearray(len(rgba))
    br, bg_g, bb = bg
    for i in range(0, len(rgba), 4):
        a = rgba[i + 3]
        inv = 255 - a
        out[i]     = (rgba[i]     * a + br   * inv + 127) // 255
        out[i + 1] = (rgba[i + 1] * a + bg_g * inv + 127) // 255
        out[i + 2] = (rgba[i + 2] * a + bb   * inv + 127) // 255
        out[i + 3] = 255
    return bytes(out)


def save_jpegs_from_png(src_png, dst_paths, quality=96):
    targets = "; ".join(f"$bmp.Save('{p}', $codec, $ep)" for p in dst_paths)
    ps = (
        "Add-Type -AssemblyName System.Drawing; "
        f"$bmp = [System.Drawing.Bitmap]::FromFile('{src_png}'); "
        "$codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object { $_.MimeType -eq 'image/jpeg' } | Select-Object -First 1; "
        "$ep = New-Object System.Drawing.Imaging.EncoderParameters(1); "
        f"$ep.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter([System.Drawing.Imaging.Encoder]::Quality, [long]{quality}); "
        f"{targets}; "
        "$bmp.Dispose()"
    )
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], check=True)


def main():
    os.makedirs(ASSETS_DIR, exist_ok=True)
    sizes = [16, 24, 32, 48, 64, 128, 256]
    entries = []
    for sz in sizes:
        rgba = render_rgba_pixels(sz)
        payload = encode_bmp_dib(sz, rgba) if sz <= 48 else encode_png(sz, rgba)
        entries.append((sz, payload))

    # Build .ico file: ICONDIR (6 bytes) + N * ICONDIRENTRY (16 bytes) + image payloads
    out = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
    offset = 6 + 16 * len(entries)
    for sz, data in entries:
        w = 0 if sz >= 256 else sz
        h = 0 if sz >= 256 else sz
        out.extend(struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(data), offset))
        offset += len(data)
    for _, data in entries:
        out.extend(data)

    with open(ICO_PATH, "wb") as f:
        f.write(out)
    print(f"[ICON] Generated {ICO_PATH} ({len(out)} bytes, sizes={sizes})")

    if "--ico-only" not in sys.argv[1:]:
        rgba512 = render_rgba_pixels(512)
        png_bytes = encode_png(512, rgba512)
        with open(PNG_PATH, "wb") as f:
            f.write(png_bytes)
        print(f"[ICON] Generated {PNG_PATH} ({len(png_bytes)} bytes, 512x512 RGBA)")

        tmp_opaque = os.path.join(ASSETS_DIR, "_tmp_mars_opaque_512.png")
        try:
            with open(tmp_opaque, "wb") as f:
                f.write(encode_png(512, composite_over_obsidian(rgba512)))
            save_jpegs_from_png(tmp_opaque, [JPG_PATH, JPEG_PATH], quality=96)
            for jp in (JPG_PATH, JPEG_PATH):
                print(f"[ICON] Generated {jp} ({os.path.getsize(jp)} bytes, 512x512 RGB JPEG)")
        finally:
            if os.path.exists(tmp_opaque):
                os.remove(tmp_opaque)


if __name__ == "__main__":
    main()
