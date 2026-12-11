"""The viewer's colors, one table for the page and the SVG, in a light and a dark theme.

The page picks the theme from prefers-color-scheme and follows changes; the SVG
carries both behind the same media query. Terrain and stuff colors (defs.py) are
the light theme's; a theme multiplies them by its terrain_shade and stuff_shade.
"""

TEAM_COLORS = {
    "light": ["#2563eb", "#dc2626", "#16a34a", "#9333ea", "#ea580c", "#0891b2"],
    "dark": ["#60a5fa", "#f87171", "#4ade80", "#c084fc", "#fb923c", "#22d3ee"],
}

THEMES = {
    "light": {
        "bg": "#f3f1ec", "panel": "#ffffff", "text": "#1f2328", "muted": "#59636e", "border": "#d0d7de",
        "accent": "#0969da", "terrain_shade": 1.0, "stuff_shade": 1.0, "grid": "rgba(0,0,0,0.07)",
        "roof": "rgba(40,40,70,0.13)", "wall": "#55565c", "outline": "rgba(0,0,0,0.55)", "neutral": "#8c8c8c",
        "tracer": "rgba(180,110,0,0.45)", "bullet": "#9a3412", "flash": "#f59e0b", "aim": "#d97706",
        "cooldown": "#2563eb", "fire": "#f97316", "explosion": "#f59e0b", "impact": "#7c2d12", "destroyed": "#dc2626",
        "hp_good": "#16a34a", "hp_bad": "#dc2626", "mental": "#9333ea", "vip": "#ca8a04", "power": "#ca8a04",
        "explosive": "#ea580c", "flammable": "#f97316", "pick": "#0f766e", "dead": "#4b5563", "select": "#0969da",
        "crossfire": "#be185d", "stun": "#a16207", "stagger": "#0e7490", "dodge": "#7c3aed", "beam": "#e11d48",
        "smoke": "#6b7280", "tox_gas": "#84cc16", "rot_stink": "#92400e", "deadlife": "#7e22ce", "shield": "#0284c7",
        "cast": "#c026d3", "shimmer": "#0891b2", "buff": "#16a34a", "debuff": "#dc2626", "rock": "#8a7671",
        "battery": "#ca8a04",
    },
    "dark": {
        "bg": "#0d1117", "panel": "#161b22", "text": "#e6edf3", "muted": "#9198a1", "border": "#30363d",
        "accent": "#4493f8", "terrain_shade": 0.42, "stuff_shade": 1.25, "grid": "rgba(255,255,255,0.06)",
        "roof": "rgba(200,200,255,0.10)", "wall": "#9a9ba3", "outline": "rgba(0,0,0,0.8)", "neutral": "#9ca3af",
        "tracer": "rgba(250,204,21,0.45)", "bullet": "#fde68a", "flash": "#fde047", "aim": "#fbbf24",
        "cooldown": "#60a5fa", "fire": "#fb923c", "explosion": "#fbbf24", "impact": "#fdba74", "destroyed": "#f87171",
        "hp_good": "#4ade80", "hp_bad": "#f87171", "mental": "#c084fc", "vip": "#facc15", "power": "#facc15",
        "explosive": "#fb923c", "flammable": "#fb923c", "pick": "#2dd4bf", "dead": "#9ca3af", "select": "#4493f8",
        "crossfire": "#f472b6", "stun": "#fde68a", "stagger": "#67e8f9", "dodge": "#c4b5fd", "beam": "#fb7185",
        "smoke": "#d1d5db", "tox_gas": "#bef264", "rot_stink": "#d97706", "deadlife": "#c084fc", "shield": "#38bdf8",
        "cast": "#f0abfc", "shimmer": "#67e8f9", "buff": "#4ade80", "debuff": "#f87171", "rock": "#a8968f",
        "battery": "#facc15",
    },
}


def shade(rgb, factor):
    return tuple(max(0, min(255, round(c * factor))) for c in rgb)


def hex_color(rgb):
    return "#{:02x}{:02x}{:02x}".format(*rgb)


# Combat Extended's marks, drawn only for a fight that records its state (so a vanilla fight's page and SVG keep
# their colors and bytes): the suppression bar (rising, suppressed, hunkering), the crouch and hunker badges, the
# reload ring and the magazine bar, the aim mode tags, pellet and fragment streaks, and an embrasure's slit.
CE_THEMES = {
    "light": {
        "suppression": "#d97706", "suppressed": "#ea580c", "hunker": "#7c3aed", "crouch": "#0f766e",
        "reload": "#2563eb", "magazine": "#64748b", "mode_aimed_shot": "#15803d", "mode_snapshot": "#b45309",
        "mode_suppress_fire": "#b91c1c", "pellet": "#4d7c0f", "fragment": "#be123c", "embrasure": "#e7e5e4",
    },
    "dark": {
        "suppression": "#fbbf24", "suppressed": "#fb923c", "hunker": "#c4b5fd", "crouch": "#5eead4",
        "reload": "#60a5fa", "magazine": "#94a3b8", "mode_aimed_shot": "#4ade80", "mode_snapshot": "#fcd34d",
        "mode_suppress_fire": "#f87171", "pellet": "#bef264", "fragment": "#fda4af", "embrasure": "#1f2937",
    },
}
