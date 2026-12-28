#pragma once
#include <cstdint>
#include <algorithm>
#include <array>

enum class WaterfallColormap { Classic = 0, Viridis = 1, Inferno = 2, Plasma = 3, Grayscale = 4 };

inline uint32_t sample_gradient(const std::array<uint32_t, 5>& stops, float t) {
    t = std::clamp(t, 0.0f, 1.0f) * 4.0f;
    int idx = std::min(3, static_cast<int>(t));
    float u = t - idx;

    uint32_t c0 = stops[idx], c1 = stops[idx + 1];
    uint8_t r0 = (c0 >> 16) & 0xFF, g0 = (c0 >> 8) & 0xFF, b0 = c0 & 0xFF;
    uint8_t r1 = (c1 >> 16) & 0xFF, g1 = (c1 >> 8) & 0xFF, b1 = c1 & 0xFF;

    uint8_t r = static_cast<uint8_t>(r0 + u * (r1 - r0));
    uint8_t g = static_cast<uint8_t>(g0 + u * (g1 - g0));
    uint8_t b = static_cast<uint8_t>(b0 + u * (b1 - b0));
    return (255u << 24) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(g) << 8) | r;
}

inline uint32_t db_to_rgba(float db, float min_db, float max_db, int cmap_id = 0) {
    float t = std::clamp((db - min_db) / (max_db - min_db), 0.0f, 1.0f);
    static constexpr std::array<uint32_t, 5> kClassic   = {0x000028, 0x0064FF, 0x00FFFF, 0xFFFF00, 0xFF2020};
    static constexpr std::array<uint32_t, 5> kViridis   = {0x440154, 0x3B528B, 0x21918C, 0x5EC962, 0xFDE725};
    static constexpr std::array<uint32_t, 5> kInferno   = {0x000004, 0x57106E, 0xBB3754, 0xF98E09, 0xFCFFA4};
    static constexpr std::array<uint32_t, 5> kPlasma    = {0x0D0887, 0x7E03A8, 0xCC4778, 0xF89540, 0xF0F921};
    static constexpr std::array<uint32_t, 5> kGrayscale = {0x080808, 0x444444, 0x808080, 0xC0C0C0, 0xFFFFFF};

    switch (static_cast<WaterfallColormap>(cmap_id)) {
        case WaterfallColormap::Viridis:   return sample_gradient(kViridis, t);
        case WaterfallColormap::Inferno:   return sample_gradient(kInferno, t);
        case WaterfallColormap::Plasma:    return sample_gradient(kPlasma, t);
        case WaterfallColormap::Grayscale: return sample_gradient(kGrayscale, t);
        default:                           return sample_gradient(kClassic, t);
    }
}
