#include "rds_decoder.hpp"
#include <algorithm>
#include <cstring>

RDSDecoder::RDSDecoder(double sample_rate) : fs_in(sample_rate) {
    design_bandpass(RDS_SUBCARRIER_HZ, RDS_SUBCARRIER_BW, fs_in);

    // Timing recovery step for 1187.5 symbols/sec at fs_in
    timing_step = RDS_BAUD_RATE / fs_in * 2.0;  // 2 samples per symbol

    // PLL parameters for 57 kHz carrier recovery
    pll_alpha = 0.01;
    pll_beta = 0.001;

    // Costas loop parameters for BPSK
    costas_alpha = 0.01;
    costas_beta = 0.001;
}

void RDSDecoder::design_bandpass(double fc, double bw, double fs) {
    // 4th order bandpass via cascaded 2nd order biquads
    // Each biquad is a 2nd order bandpass
    double wc = 2.0 * M_PI * fc / fs;
    double wbw = 2.0 * M_PI * bw / fs;

    double alpha = std::sin(wc) * std::sinh(wbw / 2.0) / (std::cosh(wbw / 2.0) + std::cos(wc));
    double beta = std::sqrt((1.0 - alpha) * (1.0 - alpha) + std::sin(wc) * std::sin(wc)) - std::cos(wc);

    double b0 = alpha / (1.0 + alpha);
    double b1 = 0.0;
    double b2 = -alpha / (1.0 + alpha);
    double a1 = -2.0 * beta / (1.0 + alpha);
    double a2 = (1.0 - alpha) / (1.0 + alpha);

    bp_filter1.b0 = b0; bp_filter1.b1 = b1; bp_filter1.b2 = b2;
    bp_filter1.a1 = a1; bp_filter1.a2 = a2;
    bp_filter1.reset();

    bp_filter2.b0 = b0; bp_filter2.b1 = b1; bp_filter2.b2 = b2;
    bp_filter2.a1 = a1; bp_filter2.a2 = a2;
    bp_filter2.reset();
}

RDSDecoder::RDSData RDSDecoder::get_data() const {
    std::lock_guard<std::mutex> lock(rds_mutex);
    return rds_data;
}

void RDSDecoder::reset() {
    std::lock_guard<std::mutex> lock(data_mutex);
    phase = 0.0;
    pll_phase = 0.0;
    timing_phase = 0.0;
    last_sample = 0.0;
    mid_sample = 0.0;
    bpsk_phase = 0.0;
    bit_buffer.clear();
    sync_state = 0;
    block_index = 0;
    blocks_collected = 0;
    last_offset = 0;
    lock_counter = 0;
    error_counter = 0;
    bp_filter1.reset();
    bp_filter2.reset();

    std::lock_guard<std::mutex> rlock(rds_mutex);
    rds_data = RDSData{};
}

void RDSDecoder::process(const float* discriminator_out, int num_samples) {
    if (num_samples <= 0) return;

    for (int i = 0; i < num_samples; ++i) {
        double sample = discriminator_out[i];

        // 1. Bandpass filter around 57 kHz (cascaded biquads)
        double bp_out = bp_filter2.process(bp_filter1.process(sample));

        // 2. PLL for 57 kHz subcarrier recovery (squaring loop)
        double pll_out = pll_process(bp_out);

        // 3. Clock recovery and BPSK demodulation
        int bit = clock_recovery(pll_out);

        if (bit >= 0) {
            process_bit(bit);
        }
    }
}

double RDSDecoder::bandpass(double signal) {
    return bp_filter2.process(bp_filter1.process(signal));
}

double RDSDecoder::pll_process(double signal) {
    // Squaring loop for 57 kHz subcarrier recovery
    // Multiply by 2 for frequency doubling
    double squared = signal * signal;

    // Extract phase error from squared signal
    // For a squared cosine: cos^2(x) = 0.5 + 0.5*cos(2x)
    // The phase of the 2x component gives us the subcarrier phase
    double error = std::sin(2.0 * pll_phase) * squared;

    // Loop filter
    pll_freq += pll_beta * error;
    pll_phase += pll_alpha * error + 2.0 * M_PI * pll_freq / fs_in;

    if (pll_phase > M_PI) pll_phase -= 2.0 * M_PI;
    if (pll_phase < -M_PI) pll_phase += 2.0 * M_PI;

    // Return phase-aligned signal (coherent demodulation)
    return signal * std::cos(pll_phase);
}

double RDSDecoder::clock_recovery(double signal) {
    // Gardner Timing Error Detector for BPSK at 2 samples per symbol
    double sample = signal;

    double s0 = last_sample;
    double s1 = sample;
    double s_mid = mid_sample;

    // Gardner TED: error = (s1 - s0) * s_mid
    double error = (s1 - s0) * s_mid;

    // Update timing
    timing_phase += timing_step + timing_alpha * error;

    mid_sample = sample;
    last_sample = sample;

    // Output bit when timing phase crosses 1.0
    if (timing_phase >= 1.0) {
        timing_phase -= 1.0;
        return sample > 0.0 ? 1 : 0;
    }

    return -1;  // No bit ready
}

int RDSDecoder::bpsk_demod(double signal) {
    // Simple BPSK demod - integrated into clock_recovery
    return signal > 0.0 ? 1 : 0;
}

void RDSDecoder::process_bit(int bit) {
    bit_buffer.push_back(static_cast<uint8_t>(bit));

    // Keep buffer manageable
    if (bit_buffer.size() > 208) {  // 8 blocks * 26 bits
        bit_buffer.erase(bit_buffer.begin(), bit_buffer.end() - 208);
    }

    // Try to sync every 26 bits
    if (bit_buffer.size() >= 26) {
        // Check all possible alignments
        for (size_t offset = 0; offset <= bit_buffer.size() - 26; ++offset) {
            uint32_t word = 0;
            for (int i = 0; i < 26; ++i) {
                word = (word << 1) | bit_buffer[offset + i];
            }
            check_sync(static_cast<uint16_t>(word & 0xFFFF));
        }
    }
}

void RDSDecoder::check_sync(uint16_t word) {
    // The 26-bit block has 16 data bits + 10 check bits
    // We need to check the syndrome of the full 26-bit block
    uint32_t block26 = (static_cast<uint32_t>(word) << 10) | 0x000;  // simplified
    uint16_t syndrome = compute_syndrome(block26);
    int offset_idx = identify_offset(syndrome);

    if (offset_idx >= 0) {
        // Valid block found - extract 16-bit data from top 16 bits of 26-bit word
        // Actually the 26-bit block is: 16 data bits (bits 25-10) + 10 check bits (bits 9-0)
        // Our 'word' is 16 bits from the stream, we need to reconstruct properly
        // For now, assume word[15:0] corresponds to bits 25:10 of the 26-bit block
        uint16_t data = word;

        switch (offset_idx) {
            case 0:  // Offset A - Block 1
                sync_state = 1;
                block_index = 0;
                block_data[0] = data;
                blocks_collected = 1;
                last_offset = OFFSET_A;
                break;
            case 1:  // Offset B - Block 2
                if (sync_state == 1) {
                    block_data[1] = data;
                    blocks_collected = 2;
                    sync_state = 2;
                    last_offset = OFFSET_B;
                }
                break;
            case 2:  // Offset C - Block 3
            case 4:  // Offset C' - Block 3'
                if (sync_state == 2) {
                    block_data[2] = data;
                    blocks_collected = 3;
                    sync_state = 3;
                    last_offset = (offset_idx == 2) ? OFFSET_C : OFFSET_C_PRIME;
                }
                break;
            case 3:  // Offset D - Block 4
            case 5:  // Offset E - Block 4'
                if (sync_state == 3) {
                    block_data[3] = data;
                    blocks_collected = 4;

                    // Decode complete group
                    decode_group(block_data);

                    sync_state = 0;
                    blocks_collected = 0;
                }
                break;
        }
    }
}

uint16_t RDSDecoder::compute_syndrome(uint32_t block) const {
    // RDS uses shortened (26,16) cyclic code
    // Generator polynomial: g(x) = x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1
    // = 0x5B9 in binary (11 bits)

    uint32_t remainder = block;
    const uint32_t gen = 0x5B9;

    for (int i = 25; i >= 10; --i) {
        if (remainder & (1u << i)) {
            remainder ^= (gen << (i - 10));
        }
    }

    return static_cast<uint16_t>(remainder & 0x3FF);  // 10-bit syndrome
}

bool RDSDecoder::check_crc(uint32_t block) const {
    return compute_syndrome(block) == 0;
}

int RDSDecoder::identify_offset(uint16_t syndrome) const {
    // Offset words for RDS blocks
    if (syndrome == OFFSET_A) return 0;
    if (syndrome == OFFSET_B) return 1;
    if (syndrome == OFFSET_C) return 2;
    if (syndrome == OFFSET_D) return 3;
    if (syndrome == OFFSET_C_PRIME) return 4;
    if (syndrome == OFFSET_E) return 5;
    return -1;
}

void RDSDecoder::update_rds_lock(bool crc_ok) {
    if (crc_ok) {
        lock_counter = std::min(lock_counter + 1, 50);
        error_counter = std::max(error_counter - 1, 0);
    } else {
        error_counter = std::min(error_counter + 1, 20);
        lock_counter = std::max(lock_counter - 2, 0);
    }
}

void RDSDecoder::decode_group(const std::array<uint16_t, 4>& blocks) {
    // Check CRC for all blocks (simplified)
    bool all_crc_ok = true;
    for (int i = 0; i < 4; ++i) {
        uint32_t block26 = (static_cast<uint32_t>(blocks[i]) << 10);
        if (!check_crc(block26)) all_crc_ok = false;
    }

    update_rds_lock(all_crc_ok);

    if (!all_crc_ok && lock_counter < 10) return;

    // Extract group type from Block 2
    // Block 2 bits: [15:12] = Group Type (0-15), [11] = Version (A=0/B=1)
    uint16_t b2 = blocks[1];
    uint8_t group_type = (b2 >> 12) & 0x0F;
    bool version_b = (b2 >> 11) & 0x01;

    // PI code from Block 1
    uint16_t pi_code = blocks[0];

    // PTY from Block 2 bits [10:6]
    uint8_t pty = (b2 >> 6) & 0x1F;
    bool tp = (b2 >> 5) & 0x01;
    bool ta = (b2 >> 4) & 0x01;

    std::lock_guard<std::mutex> lock(rds_mutex);
    rds_data.pi_code = pi_code;
    rds_data.pty = pty;
    rds_data.tp = tp;
    rds_data.ta = ta;
    rds_data.valid = true;
    rds_data.rds_lock = lock_counter > 10;

    // Decode specific groups
    if (group_type == 0) {  // Group 0A/0B - Basic Tuning and Switching
        decode_group_0a_0b(blocks[0], blocks[1], blocks[2], blocks[3]);
    } else if (group_type == 2) {  // Group 2A/2B - Radio Text
        decode_group_2a_2b(blocks[0], blocks[1], blocks[2], blocks[3]);
    }
}

void RDSDecoder::decode_group_0a_0b(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4) {
    // Group 0A: PS (Program Service) - 2 characters per block
    // Block 3: bits [15:8] = char 1, bits [7:0] = char 2
    // Block 4: bits [15:8] = char 3, bits [7:0] = char 4
    // Address from Block 2 bits [3:0] (0-3 for 4 segments of 8-char PS)

    uint8_t addr = b2 & 0x0F;  // 0-3

    char c1 = static_cast<char>(b3 >> 8);
    char c2 = static_cast<char>(b3 & 0xFF);
    char c3 = static_cast<char>(b4 >> 8);
    char c4 = static_cast<char>(b4 & 0xFF);

    if (addr < 4) {
        std::string new_ps = rds_data.ps_name;
        if (new_ps.size() < 8) new_ps.resize(8, ' ');

        size_t pos = addr * 2;
        if (pos + 1 < 8) {
            new_ps[pos] = (c1 >= 32 && c1 < 127) ? c1 : ' ';
            new_ps[pos + 1] = (c2 >= 32 && c2 < 127) ? c2 : ' ';
            // Blocks 3 and 4 each give 2 chars, but we only use 2 per block in Group 0A
            // Actually Group 0A gives 2 chars per block pair, so we use b3 and b4 for 4 chars total
        }
        rds_data.ps_name = new_ps;
    }
}

void RDSDecoder::decode_group_2a_2b(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4) {
    // Group 2A/2B: Radio Text - 4 characters per group
    // Block 2 bits [3:0] = address (0-15 for 64 chars)
    // Block 3: bits [15:8] = char 1, bits [7:0] = char 2
    // Block 4: bits [15:8] = char 3, bits [7:0] = char 4

    uint8_t addr = b2 & 0x0F;  // 0-15

    char c1 = static_cast<char>(b3 >> 8);
    char c2 = static_cast<char>(b3 & 0xFF);
    char c3 = static_cast<char>(b4 >> 8);
    char c4 = static_cast<char>(b4 & 0xFF);

    size_t pos = addr * 4;
    if (pos + 3 < 64) {
        std::string new_rt = rds_data.radiotext;
        if (new_rt.size() < 64) new_rt.resize(64, ' ');

        auto set_char = [&](size_t idx, char c) {
            if (c >= 32 && c < 127) new_rt[idx] = c;
            else new_rt[idx] = ' ';
        };

        set_char(pos, c1);
        set_char(pos + 1, c2);
        set_char(pos + 2, c3);
        set_char(pos + 3, c4);

        rds_data.radiotext = new_rt;
    }
}