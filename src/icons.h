#pragma once
// Station icons (icons.cpp). Pixels: uint32 0xAARRGGBB (= BGRA bytes), straight alpha.
#include <cstdint>
#include <string>
#include <vector>

bool IconFromFile(const std::wstring& path, int w, int h, std::vector<uint32_t>& out);   // COM initialized
void IconFromText(const std::string& text, int w, int h, std::vector<uint32_t>& out);
