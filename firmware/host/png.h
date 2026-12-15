// Tiny PNG writer (grayscale, 1/2/8 bit, stored deflate blocks). No zlib.
#pragma once

#include <stdint.h>

#include <string>

// rows: height rows of rowBytes each, already packed at bitDepth (MSB first).
bool writePngGray(const std::string &path, int width, int height, int bitDepth, const uint8_t *rows, int rowBytes);
