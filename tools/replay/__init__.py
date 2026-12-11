"""The 2D replay viewer for rwsim-replay-4 (docs/formats.md, docs/ARCHITECTURE.md "Replay viewer").

model.py reads a replay strictly and compiles it into a timeline that gives the
fight's state at any tick; defs.py reads what the drawing needs from the pack;
viewer.py writes one self-contained HTML page with a canvas player; svg.py draws
single ticks as static SVG.
"""
