// The pictures in Xbox programs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pogue {

// Reads an "XPR0" picture as red, green, blue and alpha. Empty: it isn't one, or of a kind that icons don't have
std::vector<uint8_t> ReadXpr(const uint8_t* file, size_t size, int* width, int* height);

} // namespace pogue
