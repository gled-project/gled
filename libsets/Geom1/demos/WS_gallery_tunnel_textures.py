# The textures of WS_gallery_tunnel.C: stars-muted.png, a muted starry sky for
# the tunnel's walls, and floor-dots.png, a dotted floor. Both tile without
# seams: every feature wraps around the edges. The random seed is fixed, so a
# run with the same numpy and PIL makes the same files.
#
# Usage: python3 WS_gallery_tunnel_textures.py [outdir]   (default: this directory)
# Needs numpy and PIL.

import os
import sys

import numpy as np
from PIL import Image

out = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
rng = np.random.default_rng(7)


def periodic_noise(n, cutoff):
    """Smooth noise in [0, 1] that tiles: white noise low-passed in the Fourier domain."""
    f = np.fft.fftfreq(n)
    fx, fy = np.meshgrid(f, f)
    k = np.sqrt(fx**2 + fy**2)
    spec = np.fft.fft2(rng.standard_normal((n, n))) * np.exp(-(k / cutoff)**2)
    a = np.real(np.fft.ifft2(spec))
    return (a - a.min()) / (a.max() - a.min())


def wrapped(n, cx, cy):
    """Each pixel's offset from (cx, cy) on the torus, so a feature near an edge shows across it."""
    y, x = np.mgrid[0:n, 0:n].astype(float)
    dx = (x - cx + n / 2) % n - n / 2
    dy = (y - cy + n / 2) % n - n / 2
    return dx, dy


# Walls, 512 x 512: a dark ground tinted by two layers of noise, then stars,
# galaxies and faint rings.
n = 512
img = np.zeros((n, n, 3))
base = np.array([18, 20, 36]) / 255
neb1, neb2 = periodic_noise(n, 0.012), periodic_noise(n, 0.02)
tint_a, tint_b = np.array([0.10, 0.07, 0.16]), np.array([0.04, 0.10, 0.12])
img += base + 0.55 * neb1[..., None] * tint_a + 0.45 * neb2[..., None] * tint_b

star_tints = [np.array(c) for c in ([1, 0.95, 0.85], [0.85, 0.9, 1], [1, 0.9, 0.8], [0.9, 0.95, 1], [1, 1, 1])]
for _ in range(420):
    cx, cy = rng.uniform(0, n, 2)
    dx, dy = wrapped(n, cx, cy)
    r = rng.choice([0.6, 0.8, 1.0, 1.4, 2.0], p=[0.35, 0.3, 0.2, 0.1, 0.05])
    b = rng.uniform(0.25, 0.8)
    img += (b * np.exp(-(dx**2 + dy**2) / (2 * r * r)))[..., None] * star_tints[rng.integers(len(star_tints))]

# A galaxy: an elliptical glow with a brighter core.
gal_tints = [np.array(c) for c in ([0.75, 0.7, 0.9], [0.65, 0.8, 0.85], [0.85, 0.75, 0.7], [0.7, 0.75, 0.9])]
for _ in range(7):
    cx, cy = rng.uniform(0, n, 2)
    dx, dy = wrapped(n, cx, cy)
    a, ratio, th = rng.uniform(14, 30), rng.uniform(0.3, 0.7), rng.uniform(0, np.pi)
    u = dx * np.cos(th) + dy * np.sin(th)
    v = -dx * np.sin(th) + dy * np.cos(th)
    d2 = (u / a)**2 + (v / (a * ratio))**2
    glow = 0.30 * np.exp(-d2 * 2.5) + 0.45 * np.exp(-d2 * 30)
    img += glow[..., None] * gal_tints[rng.integers(len(gal_tints))]

for _ in range(6):
    cx, cy = rng.uniform(0, n, 2)
    dx, dy = wrapped(n, cx, cy)
    rad, b = rng.uniform(14, 45), rng.uniform(0.07, 0.14)
    ring = b * np.exp(-((np.sqrt(dx**2 + dy**2) - rad)**2) / (2 * 0.9**2))
    img += ring[..., None] * np.array([0.8, 0.85, 1.0])

Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8)).save(os.path.join(out, "stars-muted.png"))

# Floor, 256 x 256: a dot every 32 pixels, a faint line every 128.
n = 256
y, x = np.mgrid[0:n, 0:n].astype(float)
img = np.zeros((n, n, 3)) + np.array([20, 22, 28]) / 255
dx, dy = (x % 32) - 16, (y % 32) - 16
img += (0.34 * np.exp(-(dx**2 + dy**2) / (2 * 1.6**2)))[..., None] * np.array([0.8, 0.85, 1.0])
lx, ly = np.minimum(x % 128, 128 - x % 128), np.minimum(y % 128, 128 - y % 128)
img += (0.08 * (np.exp(-lx**2 / 1.5) + np.exp(-ly**2 / 1.5)))[..., None] * np.array([0.8, 0.85, 1.0])

Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8)).save(os.path.join(out, "floor-dots.png"))
