#pragma once
#include <vector>
#include <string>
#include <memory>
#include <thread>
#include <atomic>
#include <mutex>
#include <ctime>
#include <cmath>
#include <algorithm>

#include "init.h"
#include "common/tracking/tracking.h"

struct SatPass {
    int norad;
    std::string name;
    uint64_t downlink_hz;
    time_t aos_time;
    time_t los_time;
    float max_el_deg;
};

class PassPredictor {
public:
    std::mutex mtx;
    std::vector<SatPass> upcoming_passes;
    std::atomic<bool> updating_tles{false};
    std::string status = "Ready";

    int tracked_norad = 0;
    std::string tracked_name;
    uint64_t tracked_base_freq = 0;
    bool auto_doppler = false;
    bool auto_capture = false;
    bool capture_active = false;
    int captured_norad = 0;

    struct SkyPt { float az_deg; float el_deg; };
    std::vector<SkyPt> tracked_arc;
    time_t tracked_aos = 0;
    time_t tracked_los = 0;
    float live_az_deg = 0.0f;
    float live_el_deg = -90.0f;
    double live_doppler_hz = 0.0;

    void update_tles_async(double lat, double lon, double alt, float min_el) {
        if (updating_tles.load()) return;
        if (tle_thread.joinable()) tle_thread.join();
        updating_tles.store(true);
        status = "Fetching TLEs...";

        tle_thread = std::thread([this, lat, lon, alt, min_el]() {
            try {
                if (satdump::db_keplers) {
                    satdump::db_keplers->autoUpdateKeplers();
                }
                compute_passes(lat, lon, alt, min_el);
                status = "TLEs updated";
            } catch (const std::exception& e) {
                status = std::string("TLE err: ") + e.what();
            }
            updating_tles.store(false);
        });
    }

    void compute_passes(double lat, double lon, double alt, float min_el) {
        if (!satdump::db_keplers) return;

        // Key weather & amateur satellites + default frequencies
        struct TargetSat { int norad; uint64_t freq; };
        const TargetSat targets[] = {
            {25338, 137620000ULL}, // NOAA 15
            {28654, 137912500ULL}, // NOAA 18
            {33591, 137100000ULL}, // NOAA 19
            {57166, 137900000ULL}, // METEOR-M2 3
            {59051, 137900000ULL}, // METEOR-M2 4
            {25544, 145800000ULL}  // ISS
        };

        std::vector<SatPass> found;
        time_t now = std::time(nullptr);
        time_t end_t = now + 24 * 3600; // Next 24 hours

        for (const auto& tgt : targets) {
            satdump::KeplerData kep;
            if (!satdump::db_keplers->getKepler(kep, tgt.norad)) continue;
            satdump::TLE tle = satdump::keplerToTle(kep);
            satdump::SatelliteTracker trk(tle);

            bool in_pass = false;
            SatPass cur{tgt.norad, kep.name, tgt.freq, 0, 0, 0.0f};

            for (time_t t = now; t <= end_t; t += 30) {
                auto obs = trk.get_observed_position(static_cast<double>(t), lat, lon, alt);
                float el_deg = static_cast<float>(obs.elevation * RAD_TO_DEG);
                if (el_deg > 0.0f) {
                    if (!in_pass) {
                        in_pass = true;
                        cur.aos_time = t;
                        cur.max_el_deg = el_deg;
                    } else if (el_deg > cur.max_el_deg) {
                        cur.max_el_deg = el_deg;
                    }
                    cur.los_time = t;
                } else if (in_pass) {
                    in_pass = false;
                    if (cur.max_el_deg >= min_el) found.push_back(cur);
                }
            }
        }

        std::sort(found.begin(), found.end(), [](const SatPass& a, const SatPass& b) {
            return a.aos_time < b.aos_time;
        });

        std::lock_guard<std::mutex> lock(mtx);
        upcoming_passes = std::move(found);
        if (!upcoming_passes.empty() && tracked_norad == 0) {
            select_target(upcoming_passes[0], lat, lon, alt);
        }
    }

    void select_target(const SatPass& p, double lat = -41.25, double lon = 174.77, double alt = 120.0) {
        tracked_norad = p.norad;
        tracked_name = p.name;
        tracked_base_freq = p.downlink_hz;
        tracked_aos = p.aos_time;
        tracked_los = p.los_time;
        tracked_arc.clear();
        if (!satdump::db_keplers) return;
        satdump::KeplerData kep;
        if (!satdump::db_keplers->getKepler(kep, p.norad)) return;
        satdump::SatelliteTracker trk(satdump::keplerToTle(kep));
        for (time_t t = p.aos_time; t <= p.los_time; t += 15) {
            auto obs = trk.get_observed_position(static_cast<double>(t), lat, lon, alt);
            float el = static_cast<float>(obs.elevation * RAD_TO_DEG);
            if (el >= 0.0f) tracked_arc.push_back({static_cast<float>(obs.azimuth * RAD_TO_DEG), el});
        }
    }

    void tick_live(double lat, double lon, double alt) {
        if (tracked_norad == 0 || !satdump::db_keplers) return;
        satdump::KeplerData kep;
        if (!satdump::db_keplers->getKepler(kep, tracked_norad)) return;
        satdump::SatelliteTracker trk(satdump::keplerToTle(kep));
        auto obs = trk.get_observed_position(static_cast<double>(std::time(nullptr)), lat, lon, alt);
        live_az_deg = static_cast<float>(obs.azimuth * RAD_TO_DEG);
        live_el_deg = static_cast<float>(obs.elevation * RAD_TO_DEG);
        // Doppler shift in Hz (range_rate is in km/s)
        live_doppler_hz = -static_cast<double>(tracked_base_freq) * (obs.range_rate / 299792.458);
    }

    ~PassPredictor() {
        if (tle_thread.joinable()) tle_thread.join();
    }

private:
    std::thread tle_thread;
};
