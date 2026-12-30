#pragma once
#include <vector>
#include <string>
#include <optional>
#include <cstdint>
#include <nlohmann/json.hpp>

struct BandPlanEntry {
    std::string name;
    uint64_t start_hz;
    uint64_t end_hz;
    uint32_t color;  // ARGB
    std::string mode;  // "WFM", "NFM", "AM", "USB", "LSB"
    std::string description;
};

struct BandPlan {
    std::string name;
    std::string id;
    std::vector<BandPlanEntry> entries;
};

class BandPlanManager {
public:
    BandPlanManager();
    ~BandPlanManager() = default;

    // Load all band plans from directory
    bool load_from_directory(const std::string& path);

    // Get available band plan names
    std::vector<std::string> get_plan_names() const;

    // Select active band plan by name
    bool select_plan(const std::string& name);

    // Get active band plan
    const BandPlan* get_active_plan() const;

    // Get entries for active plan within frequency range
    std::vector<BandPlanEntry> get_entries_in_range(uint64_t start_hz, uint64_t end_hz) const;

    // Find entry containing frequency
    std::optional<BandPlanEntry> find_entry_at(uint64_t freq_hz) const;

    // Get mode for frequency
    std::optional<std::string> get_mode_for_freq(uint64_t freq_hz) const;

private:
    std::vector<BandPlan> plans;
    int active_plan_idx = -1;

    bool parse_json_file(const std::string& filepath);
    uint32_t parse_color(const std::string& color_str);
};

inline uint32_t argb_to_imcolor(uint32_t argb) {
    uint8_t a = (argb >> 24) & 0xFF;
    uint8_t r = (argb >> 16) & 0xFF;
    uint8_t g = (argb >> 8) & 0xFF;
    uint8_t b = argb & 0xFF;
    return (a << 24) | (b << 16) | (g << 8) | r;  // ImGui uses ABGR
}