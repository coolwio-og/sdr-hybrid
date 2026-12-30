#include "bandplan.hpp"
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <iostream>

BandPlanManager::BandPlanManager() {}

bool BandPlanManager::load_from_directory(const std::string& path) {
    if (!std::filesystem::exists(path) || !std::filesystem::is_directory(path)) {
        return false;
    }

    int loaded = 0;
    for (const auto& entry : std::filesystem::directory_iterator(path)) {
        if (entry.path().extension() == ".json") {
            if (parse_json_file(entry.path().string())) {
                loaded++;
            }
        }
    }
    return loaded > 0;
}

bool BandPlanManager::parse_json_file(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) return false;

    nlohmann::json j;
    try {
        file >> j;
    } catch (...) {
        return false;
    }

    BandPlan plan;
    plan.name = j.value("name", "Unknown");
    plan.id = j.value("id", "");

    // SDR++ band plan format has "bands" array
    if (j.contains("bands") && j["bands"].is_array()) {
        for (const auto& band : j["bands"]) {
            BandPlanEntry entry;
            entry.name = band.value("name", "");
            entry.start_hz = band.value("start", 0ULL);
            entry.end_hz = band.value("end", 0ULL);
            entry.color = parse_color(band.value("color", "#FF0000"));
            entry.mode = band.value("mode", "NFM");
            entry.description = band.value("description", "");
            plan.entries.push_back(entry);
        }
    }

    if (!plan.entries.empty()) {
        plans.push_back(std::move(plan));
        return true;
    }
    return false;
}

uint32_t BandPlanManager::parse_color(const std::string& color_str) {
    // Parse hex color like "#RRGGBB" or "#AARRGGBB"
    if (color_str.empty() || color_str[0] != '#') return 0xFFFF0000;

    std::string hex = color_str.substr(1);
    if (hex.size() == 6) {
        // RGB -> ARGB with full alpha
        return 0xFF000000 | std::stoul(hex, nullptr, 16);
    } else if (hex.size() == 8) {
        return std::stoul(hex, nullptr, 16);
    }
    return 0xFFFF0000;
}

std::vector<std::string> BandPlanManager::get_plan_names() const {
    std::vector<std::string> names;
    for (const auto& p : plans) names.push_back(p.name);
    return names;
}

bool BandPlanManager::select_plan(const std::string& name) {
    for (size_t i = 0; i < plans.size(); ++i) {
        if (plans[i].name == name) {
            active_plan_idx = static_cast<int>(i);
            return true;
        }
    }
    // Try to find "New Zealand" or "Global" as default
    for (size_t i = 0; i < plans.size(); ++i) {
        if (plans[i].name.find("New Zealand") != std::string::npos ||
            plans[i].name.find("Global") != std::string::npos) {
            active_plan_idx = static_cast<int>(i);
            return true;
        }
    }
    if (!plans.empty()) {
        active_plan_idx = 0;
        return true;
    }
    return false;
}

const BandPlan* BandPlanManager::get_active_plan() const {
    if (active_plan_idx >= 0 && active_plan_idx < static_cast<int>(plans.size())) {
        return &plans[active_plan_idx];
    }
    return nullptr;
}

std::vector<BandPlanEntry> BandPlanManager::get_entries_in_range(uint64_t start_hz, uint64_t end_hz) const {
    std::vector<BandPlanEntry> result;
    const BandPlan* plan = get_active_plan();
    if (!plan) return result;

    for (const auto& entry : plan->entries) {
        if (entry.end_hz >= start_hz && entry.start_hz <= end_hz) {
            result.push_back(entry);
        }
    }
    return result;
}

std::optional<BandPlanEntry> BandPlanManager::find_entry_at(uint64_t freq_hz) const {
    const BandPlan* plan = get_active_plan();
    if (!plan) return std::nullopt;

    for (const auto& entry : plan->entries) {
        if (freq_hz >= entry.start_hz && freq_hz <= entry.end_hz) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<std::string> BandPlanManager::get_mode_for_freq(uint64_t freq_hz) const {
    auto entry = find_entry_at(freq_hz);
    if (entry) return entry->mode;
    return std::nullopt;
}