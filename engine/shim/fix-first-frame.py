from pathlib import Path

base = Path("/cache/src/wpewebkit-dfg/Source/WebKit/WebProcess/WebPage/CoordinatedGraphics")

p = base / "AcceleratedSurface.h"
s = p.read_text()
old = "        void* m_postSubBuffer { nullptr };\n"
new = "        void* m_postSubBuffer { nullptr };\n        bool m_presentedOnce { false };\n"
assert old in s
p.write_text(s.replace(old, new, 1))

p = base / "AcceleratedSurface.cpp"
s = p.read_text()
old = """#if ENABLE(DAMAGE_TRACKING)
    if (damageRects.isEmpty())
        return;
#endif

    if (m_postSubBuffer && !damageRects.isEmpty()) {
"""
new = """#if ENABLE(DAMAGE_TRACKING)
    // The first frame must always be presented; an empty damage set can be
    // reported before anything has been drawn.
    if (damageRects.isEmpty() && m_presentedOnce)
        return;
#endif
    m_presentedOnce = true;

    if (m_postSubBuffer && !damageRects.isEmpty()) {
"""
assert old in s
p.write_text(s.replace(old, new, 1))
print("first frame is always presented")
