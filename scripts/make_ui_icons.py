#!/usr/bin/env python3
"""Rebuilds the icon atlas of the GUI: opti_chess/resources/images/ui_icons.png.

One row of 96x96 cells, white on transparent (the GUI tints them), in the order of ICONS.
That order is the order of `enum class Icon` in opti_chess/ui.h: append at the end of both.
Needs Chrome or Edge (headless screenshot).

  python scripts/make_ui_icons.py
"""
import os
import subprocess
import tempfile

CELL = 96
ICONS = [  # 24x24 viewBox, round caps
    ("play", '<path d="M7 4l13 8-13 8z"/>'),
    ("stop", '<rect x="6" y="6" width="12" height="12" rx="2"/>'),
    ("prev", '<path d="M15 5l-7 7 7 7"/>'),
    ("next", '<path d="M9 5l7 7-7 7"/>'),
    ("first", '<path d="M18 5l-7 7 7 7M7 5v14"/>'),
    ("last", '<path d="M6 5l7 7-7 7M17 5v14"/>'),
    ("flip", '<path d="M7 4v16M4 7l3-3 3 3M17 20V4M14 17l3 3 3-3"/>'),
    ("add", '<path d="M12 5v14M5 12h14"/>'),
    ("best", '<path d="M12 3l2.6 5.6 6 .7-4.5 4.1 1.2 6-5.3-3-5.3 3 1.2-6L3.4 9.3l6-.7z"/>'),
    ("trash", '<path d="M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13"/>'),
    ("arrow", '<path d="M5 19L19 5M10 5h9v9"/>'),
    ("clock", '<circle cx="12" cy="12" r="8"/><path d="M12 7v5l3 2"/>'),
    ("paste", '<rect x="6" y="5" width="12" height="16" rx="2"/><path d="M9 5V3h6v2M9 12h6M9 16h4"/>'),
    ("copy", '<rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V4H4v12h4"/>'),
    ("gear", '<circle cx="12" cy="12" r="3"/><path d="M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M18.4 5.6l-2.1 2.1M7.7 16.3l-2.1 2.1"/>'),
    ("user", '<circle cx="12" cy="8" r="4"/><path d="M4 21c1-5 4-7 8-7s7 2 8 7"/>'),
    ("bot", '<rect x="5" y="8" width="14" height="11" rx="3"/><path d="M12 8V4M9.500 13v1M14.500 13v1M3 12v3M21 12v3"/>'),
    ("puzzle", '<path d="M4 9h4a2 2 0 1 1 4 0h4v4a2 2 0 1 1 0 4v3H4z"/>'),
    ("camera", '<rect x="3" y="7" width="18" height="13" rx="2"/><circle cx="12" cy="13.5" r="3.5"/><path d="M8 7l1.5-3h5L16 7"/>'),
    ("globe", '<circle cx="12" cy="12" r="8.5"/><path d="M3.5 12h17M12 3.5c3 3 3 14 0 17M12 3.5c-3 3-3 14 0 17"/>'),
    ("board", '<rect x="4" y="4" width="16" height="16" rx="2"/><path d="M12 4v16M4 12h16"/>'),
    ("chart", '<path d="M4 20V10M10 20V4M16 20v-7M21 20H3"/>'),
    ("save", '<path d="M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6"/>'),
    ("full", '<path d="M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"/>'),
    ("branch", '<circle cx="6" cy="6" r="2"/><circle cx="6" cy="18" r="2"/><circle cx="18" cy="8" r="2"/><path d="M6 8v8M18 10c0 4-6 3-11 6"/>'),
    ("bolt", '<path d="M13 3L5 14h6l-1 7 8-11h-6z"/>'),
    ("link", '<path d="M10 14l4-4M8 11l-3 3a4 4 0 0 0 5.5 5.5l3-3M16 13l3-3A4 4 0 0 0 13.5 4.5l-3 3"/>'),
    ("flask", '<path d="M9 3h6M10 3v6l-5 9a2 2 0 0 0 2 3h10a2 2 0 0 0 2-3l-5-9V3M8 15h8"/>'),
    ("check", '<path d="M5 12.5l4.5 4.5L19 7"/>'),
    ("cross", '<path d="M6 6l12 12M18 6L6 18"/>'),
    ("list", '<path d="M9 6h11M9 12h11M9 18h11M4 6h.01M4 12h.01M4 18h.01"/>'),
    ("lens", '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M15.5 15.5L21 21"/>'),
]
BROWSERS = (
    r"C:\Program Files\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
)


def main():
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "opti_chess", "resources", "images", "ui_icons.png")
    out = os.path.normpath(out)
    cells = "".join(
        f'<svg width="{CELL}" height="{CELL}" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.5" '
        f'stroke-linecap="round" stroke-linejoin="round" style="position:absolute;top:0;left:{i * CELL}px">{body}</svg>'
        for i, (_, body) in enumerate(ICONS))
    browser = next(p for p in BROWSERS if os.path.exists(p))
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        page = os.path.join(tmp, "icons.html")
        with open(page, "w", encoding="utf-8") as f:
            f.write(f'<!doctype html><body style="margin:0;background:transparent">{cells}</body>')
        subprocess.run([browser, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--default-background-color=00000000",
                        "--force-device-scale-factor=1", f"--window-size={len(ICONS) * CELL},{CELL}",
                        "--user-data-dir=" + os.path.join(tmp, "profile"), "--screenshot=" + out,
                        "file:///" + page.replace("\\", "/")],
                       check=True, capture_output=True, timeout=60, creationflags=0x08000000)
    print(f"{len(ICONS)} icons -> {out}")


if __name__ == "__main__":
    main()
