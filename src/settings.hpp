#pragma once
#include <string>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <cstdlib>

inline std::string get_home_dir() { const char* h = std::getenv("HOME"); return h ? h : "/tmp"; }

struct AppSettings {
    double observer_lat = -41.2500;   // Ngaio, Wellington, NZ
    double observer_lon = 174.7700;
    double observer_alt = 120.0;      // meters ASL
    float min_pass_el   = 15.0f;      // degrees
    char output_dir[256] = "";
    float default_gain  = 28.0f;
    bool auto_update_tles = false;

    std::string filepath = get_home_dir() + "/sdr-hybrid/settings.txt";

    AppSettings() { snprintf(output_dir, sizeof(output_dir), "%s/Downloads", get_home_dir().c_str()); load(); }

    void save() const {
        std::ofstream out(filepath);
        if (!out.is_open()) return;
        out << "lat=" << observer_lat << "\n"
            << "lon=" << observer_lon << "\n"
            << "alt=" << observer_alt << "\n"
            << "min_el=" << min_pass_el << "\n"
            << "out_dir=" << output_dir << "\n"
            << "def_gain=" << default_gain << "\n"
            << "auto_tle=" << (auto_update_tles ? 1 : 0) << "\n";
    }

    void load() {
        std::ifstream in(filepath);
        if (!in.is_open()) { save(); return; }
        std::string line;
        while (std::getline(in, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (k == "lat") observer_lat = std::stod(v);
            else if (k == "lon") observer_lon = std::stod(v);
            else if (k == "alt") observer_alt = std::stod(v);
            else if (k == "min_el") min_pass_el = std::stof(v);
            else if (k == "out_dir") snprintf(output_dir, sizeof(output_dir), "%s", v.c_str());
            else if (k == "def_gain") default_gain = std::stof(v);
            else if (k == "auto_tle") auto_update_tles = (std::stoi(v) != 0);
        }
    }
};
