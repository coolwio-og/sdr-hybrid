#pragma once
#include <vector>
#include <complex>
#include <cmath>
#include <atomic>
#include <mutex>
#include <array>
#include <string>
#include <cstdint>

// NaN guard
inline double sanitize(double v) {
    if (!std::isfinite(v)) return 0.0;
    return v;
}

class RDSDecoder {
public:
    struct RDSData {
        std::string ps_name;           // Program Service (8 chars)
        std::string radiotext;         // Radio Text (64 chars)
        uint8_t pty = 0;               // Program Type (0-31)
        bool ta = false;               // Traffic Announcement
        bool tp = false;               // Traffic Program
        bool stereo = false;           // Stereo indicator
        bool artificial_head = false;  // Artificial Head
        bool compressed = false;       // Compressed
        bool dynamic_pty = false;      // Dynamic PTY
        uint16_t pi_code = 0;          // Program Identification
        bool valid = false;
        bool rds_lock = false;
        bool sync_locked = false;      // RDS sync achieved (blocks decoded)
        int valid_blocks = 0;          // Number of valid blocks decoded

        // Diagnostics
        int blocks_decoded = 0;
        int crc_errors = 0;
        double carrier_level = 0.0;    // 57 kHz bandpass RMS
        double input_rms = 0.0;        // Discriminator input RMS
        bool carrier_locked = false;
        bool clock_locked = false;
    };

    // sample_rate: input sample rate of FM discriminator output (e.g., 256000 for 256 kHz)
    RDSDecoder(double sample_rate = 256000.0);
    ~RDSDecoder() = default;

    // Process FM discriminator output (real-valued, at sample_rate) for RDS
    // The discriminator output contains the RDS subcarrier at 57 kHz
    void process(const float* discriminator_out, int num_samples);

    // Get current RDS data (thread-safe)
    RDSData get_data() const;

    // Reset decoder (call when VFO frequency changes significantly)
    void reset();

    // Check if RDS is currently locked
    bool is_locked() const { return lock_counter > 10; }

private:
    // RDS constants
    static constexpr double RDS_SUBCARRIER_HZ = 57000.0;
    static constexpr double RDS_BAUD_RATE = 1187.5;
    static constexpr double RDS_SUBCARRIER_BW = 2400.0;  // ±2.4 kHz around 57 kHz

    // 26-bit RDS block structure: 16-bit data + 10-bit CRC/checkword
    // Offset words per EN 50067 (RDS standard):
    // A=0x0FC, B=0x198, C=0x168, C'=0x350, D=0x1B4, E=0x000
    static constexpr uint16_t OFFSET_A = 0x0FC;
    static constexpr uint16_t OFFSET_B = 0x198;
    static constexpr uint16_t OFFSET_C = 0x168;
    static constexpr uint16_t OFFSET_C_PRIME = 0x350;
    static constexpr uint16_t OFFSET_D = 0x1B4;
    static constexpr uint16_t OFFSET_E = 0x000;

    // Manchester/biphase decoding constants
    static constexpr double RDS_HALF_BAUD_RATE = 2375.0;  // 2x baud for Manchester (half-bits/sec)

    // PTY names (32 entries, 0-31)
public:
    static constexpr const char* PTY_NAMES[32] = {
        "No program", "News", "Current Affairs", "Information",
        "Sport", "Education", "Drama", "Culture",
        "Science", "Varied", "Pop Music", "Rock Music",
        "Easy Listening", "Light Classical", "Serious Classical", "Other Music",
        "Weather", "Finance", "Children's", "Social Affairs",
        "Religion", "Phone In", "Travel", "Leisure",
        "Jazz Music", "Country Music", "National Music", "Oldies Music",
        "Folk Music", "Documentary", "Alarm Test", "Alarm"
    };

private:
    double fs_in;

    // Bandpass filter for 57 kHz subcarrier (4th order via cascaded biquads)
    struct Biquad {
        double b0=0, b1=0, b2=0, a1=0, a2=0;
        double x1=0, x2=0, y1=0, y2=0;
        void reset() { x1=x2=y1=y2=0; }
        double process(double in) {
            double out = b0*in + b1*x1 + b2*x2 - a1*y1 - a2*y2;
            x2 = x1; x1 = in;
            y2 = y1; y1 = out;
            return sanitize(out);
        }
    } bp_filter1, bp_filter2;

    // PLL for 57 kHz subcarrier recovery (squaring loop with NCO)
    double nco_phase = 0.0;
    double nco_freq = RDS_SUBCARRIER_HZ;
    double pll_alpha = 0.01;
    double pll_beta = 0.001;

    // PLL loop filter state (moved from static in function)
    double pll_i_lp = 0.0;
    double pll_q_lp = 0.0;

    // Clock recovery for 2375 half-bits/sec (Manchester, Gardner TED, 2 samples/half-bit)
    double timing_phase = 0.0;
    double timing_step = 0.0;
    double timing_alpha = 0.02;  // Increased for faster clock acquisition
    double last_sample = 0.0;
    double mid_sample = 0.0;

    // Manchester/biphase half-bit buffer
    int half_bit_buffer[2] = {0, 0};
    int half_bit_idx = 0;

    // Manchester phase tracking: 0 = even half-bits, 1 = odd half-bits
    int manchester_phase = 0;
    bool manchester_phase_valid = false;

    // Bit stream
    std::vector<uint8_t> bit_buffer;
    std::mutex data_mutex;

    // Block sync - collect 26-bit blocks
    int sync_state = 0;  // 0=searching, 1=found A, 2=found B, 3=collecting
    std::array<uint16_t, 4> block_data = {0, 0, 0, 0};
    int blocks_collected = 0;
    uint32_t current_block26 = 0;
    int current_block_bits = 0;

    // Decoded data
    mutable std::mutex rds_mutex;
    RDSData rds_data;

    // Lock detection
    int lock_counter = 0;
    int error_counter = 0;

    // Filter design
    void design_bandpass(double fc, double bw, double fs);

    // Processing stages
    double bandpass(double signal);
    double pll_process(double signal);
    double clock_recovery(double signal);
    void process_bit(int raw_bit);
    void check_sync(uint32_t block26);
    void decode_group(const std::array<uint16_t, 4>& blocks);
    void decode_group_0a_0b(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4);
    void decode_group_2a_2b(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4);
    uint16_t compute_syndrome(uint32_t block) const;
    bool check_crc(uint32_t block) const;
    int identify_offset(uint16_t syndrome) const;
    void update_rds_lock(bool crc_ok);
};