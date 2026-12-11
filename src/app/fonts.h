// The three typefaces, linked into the program by cmake/EmbedBinary.cmake.
// Both are licensed under the SIL Open Font License, see assets/fonts.
#pragma once

#include <cstddef>

extern const unsigned char siu_font_label[];  // Quicksand Bold: labels
extern const std::size_t siu_font_label_size;
extern const unsigned char siu_font_number[];  // JetBrains Mono ExtraBold: numbers
extern const std::size_t siu_font_number_size;
extern const unsigned char siu_font_logo[];  // Fredoka SemiBold: the word of the logo
extern const std::size_t siu_font_logo_size;
