"""Generates transparent RGBA vicemon.png and multi-res vicemon.ico from assets/vicemon_logo.jpg."""

from __future__ import annotations

from pathlib import Path
import numpy as np
from PIL import Image


def sd_rounded_box(
    px: np.ndarray,
    py: np.ndarray,
    cx: float,
    cy: float,
    hx: float,
    hy: float,
    r: float,
) -> np.ndarray:
    qx = np.abs(px - cx) - (hx - r)
    qy = np.abs(py - cy) - (hy - r)
    outside = np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0))
    inside = np.minimum(np.maximum(qx, qy), 0.0)
    return outside + inside - r


def main() -> None:
    repo_root = Path(__file__).resolve().parent.parent
    assets_dir = repo_root / "assets"
    src_path = assets_dir / "vicemon_logo.jpg"

    src = Image.open(src_path).convert("RGBA")
    w, h = src.size
    arr = np.asarray(src, dtype=np.float32)

    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)

    # Exact rounded-square SDF inset ~3.5px inside the dark tile boundary (45..978) to eliminate all white fringe
    sd = sd_rounded_box(xx, yy, (w - 1) * 0.5, (h - 1) * 0.5, hx=463.0, hy=463.0, r=164.0)
    alpha = np.clip(0.5 - sd, 0.0, 1.0)

    # Zero RGB outside tile to avoid fringe during Lanczos downsampling
    arr[..., :3] *= (alpha > 0.001)[..., None]
    arr[..., 3] = alpha * 255.0

    masked = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), mode="RGBA")
    cropped = masked.crop((36, 36, 988, 988))

    png_path = assets_dir / "vicemon.png"
    ico_path = assets_dir / "vicemon.ico"

    img_256 = cropped.resize((256, 256), Image.Resampling.LANCZOS)
    img_256.save(png_path, format="PNG")
    cropped.save(
        ico_path,
        format="ICO",
        sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (256, 256)],
    )
    print(f"Generated {png_path} and {ico_path} from {src_path}")


if __name__ == "__main__":
    main()
