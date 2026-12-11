#pragma once

// The game area draws nothing. The Simulation calls the areas' ticks and
// listener steps in the game's order; every Verse.Rand call of those steps is
// made inside the area that ports it, on that area's purposes
// (docs/ARCHITECTURE.md, Game). No purpose of rwsim::rng_purpose belongs to
// game, and the tick loop's order alone decides which stream a draw falls in.
