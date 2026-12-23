#include "icon.h"

#include <algorithm>
#include <cstring>

namespace pogue {

namespace {

struct Colour
{
  uint8_t r, g, b, a;
};

uint32_t Read16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t Read32(const uint8_t* p) { return Read16(p) | Read16(p + 2) << 16; }
uint8_t Wide(uint32_t value, int bits) { return uint8_t((value & ((1u << bits) - 1)) * 255 / ((1u << bits) - 1)); }
Colour From565(uint32_t v) { return {Wide(v >> 11, 5), Wide(v >> 5, 6), Wide(v, 5), 255}; }

Colour Mix(Colour a, Colour b, int part, int of)
{
  const auto mix = [&](int x, int y) { return uint8_t((x * (of - part) + y * part) / of); };
  return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 255};
}

// Four by four pixels of DXT1 (`kind` 1), DXT3 or DXT5
void ReadBlock(const uint8_t* block, int kind, Colour out[16])
{
  int alpha[16];
  std::fill(alpha, alpha + 16, 255);
  if (kind != 1)
  {
    uint64_t bits;
    std::memcpy(&bits, block, 8);
    if (kind == 3)
      for (int i = 0; i < 16; ++i) alpha[i] = int(bits >> (4 * i) & 15) * 17;
    else
    {
      int steps[8] = {block[0], block[1], 0, 0, 0, 0, 0, 255};
      const int between = steps[0] > steps[1] ? 7 : 5;
      for (int i = 1; i < between; ++i) steps[i + 1] = (steps[0] * (between - i) + steps[1] * i) / between;
      for (int i = 0; i < 16; ++i) alpha[i] = steps[bits >> (16 + 3 * i) & 7];
    }
    block += 8;
  }
  const uint32_t first = Read16(block), second = Read16(block + 2), chosen = Read32(block + 4);
  const bool holes = kind == 1 && first <= second;
  Colour colours[4] = {From565(first), From565(second), {}, {}};
  colours[2] = holes ? Mix(colours[0], colours[1], 1, 2) : Mix(colours[0], colours[1], 1, 3);
  if (!holes) colours[3] = Mix(colours[0], colours[1], 2, 3);
  for (int i = 0; i < 16; ++i)
  {
    out[i] = colours[chosen >> (2 * i) & 3];
    if (kind != 1) out[i].a = uint8_t(alpha[i]);
  }
}

// Where a pixel is in a picture kept in Z order, as the console's graphics chip likes them: the bits of x and y take turns
// until the shorter side has none left
size_t ZOrder(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
  size_t at = 0;
  int bit = 0;
  for (uint32_t place = 1; place < width || place < height; place <<= 1)
  {
    if (place < width) at |= size_t((x & place) != 0) << bit++;
    if (place < height) at |= size_t((y & place) != 0) << bit++;
  }
  return at;
}

} // namespace

std::vector<uint8_t> ReadXpr(const uint8_t* file, size_t size, int* out_width, int* out_height)
{
  if (size < 0x20 || std::memcmp(file, "XPR0", 4)) return {};
  const uint32_t format = Read32(file + 0x18), extent = Read32(file + 0x1C);
  const size_t start = size_t(Read32(file + 8)) + Read32(file + 0x10);
  // A picture whose sides aren't powers of two has them in the last word
  const uint32_t width = extent ? (extent & 0xFFF) + 1 : 1u << (format >> 20 & 15);
  const uint32_t height = extent ? (extent >> 12 & 0xFFF) + 1 : 1u << (format >> 24 & 15);
  if (width > 1024 || height > 1024 || start >= size) return {};
  const uint8_t* data = file + start;
  const size_t left = size - start;
  std::vector<uint8_t> out(size_t(width) * height * 4);
  const auto put = [&](uint32_t x, uint32_t y, Colour colour) { std::memcpy(&out[(size_t(y) * width + x) * 4], &colour, 4); };
  *out_width = int(width), *out_height = int(height);

  const uint32_t kind = format >> 8 & 0xFF;
  if (kind == 0x0C || kind == 0x0E || kind == 0x0F)
  {
    const int dxt = kind == 0x0C ? 1 : kind == 0x0E ? 3 : 5;
    const size_t block = dxt == 1 ? 8 : 16, across = (width + 3) / 4, down = (height + 3) / 4;
    if (across * down * block > left) return {};
    for (size_t i = 0; i < across * down; ++i)
    {
      Colour pixels[16];
      ReadBlock(data + i * block, dxt, pixels);
      for (uint32_t p = 0; p < 16; ++p)
      {
        const uint32_t x = uint32_t(i % across) * 4 + p % 4, y = uint32_t(i / across) * 4 + p / 4;
        if (x < width && y < height) put(x, y, pixels[p]);
      }
    }
    return out;
  }

  // The kinds without compression: in Z order, or in rows
  const bool rows = kind == 0x10 || kind == 0x11 || kind == 0x12 || kind == 0x1C || kind == 0x1D || kind == 0x1E;
  const bool wide = kind == 0x06 || kind == 0x07 || kind == 0x12 || kind == 0x1E;
  if (!rows && (kind < 0x02 || kind > 0x07)) return {};
  const size_t pixel = wide ? 4 : 2, row = rows && extent ? size_t((extent >> 24 & 0xFF) + 1) * 64 : width * pixel;
  if (row < width * pixel || (rows ? row * height : size_t(width) * height * pixel) > left) return {};
  for (uint32_t y = 0; y < height; ++y)
    for (uint32_t x = 0; x < width; ++x)
    {
      const uint8_t* p = data + (rows ? y * row + x * pixel : ZOrder(x, y, width, height) * pixel);
      const uint32_t v = Read16(p);
      Colour colour{};
      switch (kind)
      {
        case 0x06: case 0x12: colour = {p[2], p[1], p[0], p[3]}; break;
        case 0x07: case 0x1E: colour = {p[2], p[1], p[0], 255}; break;
        case 0x05: case 0x11: colour = From565(v); break;
        case 0x04: case 0x1D: colour = {Wide(v >> 8, 4), Wide(v >> 4, 4), Wide(v, 4), Wide(v >> 12, 4)}; break;
        default:
          colour = {Wide(v >> 10, 5), Wide(v >> 5, 5), Wide(v, 5), uint8_t(v & 0x8000 || kind == 0x03 || kind == 0x1C ? 255 : 0)};
      }
      put(x, y, colour);
    }
  return out;
}

} // namespace pogue
