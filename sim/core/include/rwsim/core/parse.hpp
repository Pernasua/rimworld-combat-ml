#pragma once

// Text to number conversion with the game's semantics. The .NET Framework
// float.Parse goes through double and then narrows, so every float is parsed as
// a double first and cast. Ranges ("1~3") and tuples ("(1, 2, 3)") follow
// Verse.ParseHelper.

#include <cstdint>
#include <string_view>

namespace rwsim::parse {

std::string_view trim(std::string_view text);

bool to_double(std::string_view text, double& out);
bool to_float(std::string_view text, float& out);
bool to_int(std::string_view text, int& out);
bool to_int64(std::string_view text, std::int64_t& out);
// "true"/"false" in any case, as bool.Parse accepts.
bool to_bool(std::string_view text, bool& out);

// "(a, b, c)" or "a,b,c": exactly count floats.
bool float_tuple(std::string_view text, float* out, int count);
bool int_tuple(std::string_view text, int* out, int count);

// FloatRange/IntRange text: "a~b", or a single number meaning a~a.
bool float_range(std::string_view text, float& min, float& max);
bool int_range(std::string_view text, int& min, int& max);

}  // namespace rwsim::parse
