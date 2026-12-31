"""Build the editor's lightweight vector catalog from vendored Lucide SVGs.

Requires svg.path only when regenerating. The editor uses the generated header.
"""
from pathlib import Path
import math
import xml.etree.ElementTree as ET
from svg.path import parse_path, Move, Line, Close

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Editor/UI/Lucide"
ICONS = {
    "Light": "lightbulb", "SpotLight": "flashlight",
    "DirectionalLight": "sun", "AreaLight": "lamp-ceiling",
    "Physics": "weight", "Script": "file-code", "Animation": "clapperboard",
    "Audio": "audio-lines", "Camera": "camera", "Folder": "folder",
    "Model": "layers", "Image": "image", "Inspector": "sliders-horizontal",
}

def paths_for(element):
    tag = element.tag.rsplit("}", 1)[-1]
    a = element.attrib
    if tag == "path":
        return a["d"]
    if tag == "line":
        return f"M{a['x1']} {a['y1']} L{a['x2']} {a['y2']}"
    if tag in ("circle", "ellipse"):
        x, y = float(a["cx"]), float(a["cy"])
        rx = float(a.get("r", a.get("rx", 0)))
        ry = float(a.get("r", a.get("ry", 0)))
        return f"M{x-rx} {y} A{rx} {ry} 0 1 0 {x+rx} {y} A{rx} {ry} 0 1 0 {x-rx} {y} Z"
    if tag == "rect":
        x, y = float(a.get("x", 0)), float(a.get("y", 0))
        w, h = float(a["width"]), float(a["height"])
        rx = min(float(a.get("rx", 0)), w / 2, h / 2)
        if rx <= 0:
            return f"M{x} {y} h{w} v{h} h{-w} Z"
        return (f"M{x+rx} {y} H{x+w-rx} A{rx} {rx} 0 0 1 {x+w} {y+rx} "
                f"V{y+h-rx} A{rx} {rx} 0 0 1 {x+w-rx} {y+h} H{x+rx} "
                f"A{rx} {rx} 0 0 1 {x} {y+h-rx} V{y+rx} A{rx} {rx} 0 0 1 {x+rx} {y} Z")
    if tag in ("polyline", "polygon"):
        return "M" + a["points"] + (" Z" if tag == "polygon" else "")
    raise ValueError(f"Unsupported SVG element: {tag}")

def main():
    points, strokes, icons = [], [], []
    for icon, name in ICONS.items():
        first = len(strokes)
        for element in ET.parse(SOURCE / f"{name}.svg").getroot():
            current = []
            def flush():
                if len(current) >= 2:
                    strokes.append((len(points), len(current)))
                    points.extend(current)
                current.clear()
            for segment in parse_path(paths_for(element)):
                if isinstance(segment, Move):
                    flush()
                    current.append(segment.end)
                else:
                    if not current:
                        current.append(segment.start)
                    steps = 1 if isinstance(segment, (Line, Close)) else max(4, math.ceil(segment.length() / 1.5))
                    current.extend(segment.point(i / steps) for i in range(1, steps + 1))
            flush()
        icons.append((icon, first, len(strokes) - first))
    out = ["// Generated from vendored Lucide SVGs. See Editor/UI/Lucide/LICENSE.",
           "#pragma once", "namespace MaraeUI::LucideVectors {",
           "struct Point { float x, y; };", "struct Stroke { int first, count; };",
           "struct Icon { int first, count; };", "inline constexpr Point points[] = {"]
    out.extend(f"    {{{p.real:.4f}f, {p.imag:.4f}f}}," for p in points)
    out.append("};\ninline constexpr Stroke strokes[] = {")
    out.extend(f"    {{{a}, {b}}}," for a, b in strokes)
    out.append("};\ninline constexpr Icon Find(EditorIcon icon) {\n    switch (icon) {")
    out.extend(f"    case EditorIcon::{name}: return {{{a}, {b}}};" for name, a, b in icons)
    out.extend(["    default: return {0, 0};", "    }", "}", "}"])
    (ROOT / "Editor/UI/LucideVectors.h").write_text("\n".join(out) + "\n", encoding="utf-8")

if __name__ == "__main__":
    main()
