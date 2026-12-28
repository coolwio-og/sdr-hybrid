#pragma once
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <cstdint>
#include <cstdlib>

struct Bookmark {
    std::string name;
    uint64_t freq_hz;
    int mode;      // 0=WFM, 1=NFM, 2=AM, 3=USB, 4=LSB
    float bw_hz;
};

class BookmarkManager {
public:
    std::vector<Bookmark> items;
    std::string filepath = std::string(std::getenv("HOME") ? std::getenv("HOME") : "/tmp") + "/sdr-hybrid/bookmarks.txt";

    BookmarkManager() {
        if (!load()) {
            // Preload local Wellington & Satellite presets
            items = {
                {"The Hits 104.5 (Wellington)", 104500000ULL, 0, 180000.0f},
                {"Radio Active 88.6 FM",        88600000ULL,  0, 180000.0f},
                {"RNZ National 101.3 FM",       101300000ULL, 0, 180000.0f},
                {"NOAA 15 (APT)",               137620000ULL, 1, 40000.0f},
                {"NOAA 18 (APT)",               137912500ULL, 1, 40000.0f},
                {"NOAA 19 (APT)",               137100000ULL, 1, 40000.0f},
                {"Meteor-M2 3 (LRPT)",          137900000ULL, 1, 130000.0f},
                {"Meteor-M2 4 (LRPT)",          137100000ULL, 1, 130000.0f},
                {"ISS APRS Packet",             145825000ULL, 1, 15000.0f},
                {"Marine Ch 16 (Distress)",     156800000ULL, 1, 12500.0f},
                {"Wellington Tower (Airband)",  118800000ULL, 2, 10000.0f}
            };
            save();
        }
    }

    void add(const std::string& name, uint64_t freq, int mode, float bw) {
        items.push_back({name.empty() ? "Unnamed" : name, freq, mode, bw});
        save();
    }

    void remove(size_t idx) {
        if (idx < items.size()) {
            items.erase(items.begin() + idx);
            save();
        }
    }


    void save() const {
        std::ofstream out(filepath);
        for (const auto& b : items) {
            out << b.name << "|" << b.freq_hz << "|" << b.mode << "|" << b.bw_hz << "\n";
        }
    }

    bool load() {
        std::ifstream in(filepath);
        if (!in.is_open()) return false;
        items.clear();
        std::string line;
        while (std::getline(in, line)) {
            std::stringstream ss(line);
            std::string name, f_str, m_str, bw_str;
            if (std::getline(ss, name, '|') && std::getline(ss, f_str, '|') &&
                std::getline(ss, m_str, '|') && std::getline(ss, bw_str, '|')) {
                items.push_back({name, std::stoull(f_str), std::stoi(m_str), std::stof(bw_str)});
            }
        }
        return !items.empty();
    }
};
