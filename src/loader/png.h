#pragma once

#include <string>
#include <vector>

// Decode PNG bytes already read from an O_NOFOLLOW fd. Does not open a path.
// Sets QImageReader::setAllocationLimit(1). Never passes 0.
bool decode_png_asset(const std::string &bytes, int *width, int *height,
                      std::vector<unsigned char> *rgba);
