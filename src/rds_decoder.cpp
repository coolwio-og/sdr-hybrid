#include "rds_decoder.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

RDSDecoder::RDSDecoder(double sample_rate) : fs_in(sample_rate) {
    design_bandpass(RDS_SUBCARRIER_HZ, RDS_SUBCARRIER_BW, fs_in);

    // Timing recovery using Gardner TED with interpolation (2 samples/symbol)
    timing_step = RDS_HALF_BAUD_RATE / fs_in;
    samples_per_halfbit = static_cast<int>(std::round(fs_in / RDS_HALF_BAUD_RATE));
    timing_phase = 0.0;

    // PLL parameters for 57 kHz carrier recovery
    // Squaring loop: need wider bandwidth to acquire, then narrow to track
    pll_alpha = 0.05;   // Increased for faster acquisition
    pll_beta = 0.005;   // Increased for faster acquisition
}

void RDSDecoder::design_bandpass(double fc, double bw, double fs) {
    (void)bw;  // Use fixed R=0.92 for stability, independent of bw
    
    double wc = 2.0 * M_PI * fc / fs;

    // Stable 2nd order bandpass: poles at R*exp(±j*wc)
    double R = 0.92;  // Pole radius < 1 for stability
    double cos_wc = std::cos(wc);
    
    // Stable 2nd order bandpass: poles at R*exp(±j*wc)
    double a1 = -2.0 * R * cos_wc;
    double a2 = R * R;
    double b0 = (1.0 - a2) / 2.0;
    double b1 = 0.0;
    double b2 = -b0;

    // Sanitize all coefficients
    b0 = sanitize(b0);
    b1 = sanitize(b1);
    b2 = sanitize(b2);
    a1 = sanitize(a1);
    a2 = sanitize(a2);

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
    nco_phase = 0.0;
    nco_freq = RDS_SUBCARRIER_HZ;
    timing_phase = 0.0;
    timing_integral = 0.0;
    delay_write = 0;
    for (int i = 0; i < MAX_DELAY; ++i) delay_line[i] = 0.0;
    half_bit_count = 0;
    prev_half_bit_align0 = 0;
    prev_half_bit_align1 = 0;
    first_half_bit = true;
    bit_buffer.clear();
    sync_state = 0;
    blocks_collected = 0;
    current_block26 = 0;
    current_block_bits = 0;
    lock_counter = 0;
    error_counter = 0;
    phase_align0 = PhaseTracker{};
    phase_align1 = PhaseTracker{};
    active_phase = -1;
    bp_filter1.reset();
    bp_filter2.reset();
    pll_i_lp = 0.0;
    pll_q_lp = 0.0;

    std::lock_guard<std::mutex> rlock(rds_mutex);
    rds_data = RDSData{};
}

void RDSDecoder::process(const float* discriminator_out, int num_samples) {
    if (num_samples <= 0) return;

    // Compute input RMS for diagnostics
    double in_rms = 0.0;
    for (int i = 0; i < num_samples; ++i) {
        double v = discriminator_out[i];
        in_rms += v * v;
    }
    in_rms = std::sqrt(in_rms / std::max(1, num_samples));

    double bp_rms = 0.0;
    int bp_count = 0;

    for (int i = 0; i < num_samples; ++i) {
        double sample = discriminator_out[i];

        // 1. Bandpass filter around 57 kHz (cascaded biquads)
        double bp_out = bp_filter2.process(bp_filter1.process(sample));
        bp_rms += bp_out * bp_out;
        bp_count++;

        // 2. PLL for 57 kHz subcarrier recovery (squaring loop)
        double pll_out = pll_process(bp_out);

        // 3. Clock recovery and BPSK demodulation (Gardner TED with interpolation)
        int bit = clock_recovery(pll_out);

        if (bit >= 0) {
            process_bit(bit);
        }
    }

    // Update diagnostics - carrier_level is updated in pll_process
    // Just update input_rms here
    {
        std::lock_guard<std::mutex> lock(rds_mutex);
        rds_data.input_rms = in_rms;
    }
}

double RDSDecoder::bandpass(double signal) {
    signal = sanitize(signal);
    double out1 = bp_filter1.process(signal);
    double out2 = bp_filter2.process(out1);
    return sanitize(out2);
}

double RDSDecoder::pll_process(double signal) {
    signal = sanitize(signal);
    nco_phase = sanitize(nco_phase);
    nco_freq = sanitize(nco_freq);

    // Squaring loop for 57 kHz subcarrier recovery
    // Multiply signal by cos(2*nco_phase) and sin(2*nco_phase) to get I/Q at 2x frequency
    double double_phase = 2.0 * nco_phase;
    double cos_2 = std::cos(double_phase);
    double sin_2 = std::sin(double_phase);

    // Mix down to baseband at 2x frequency
    double i_baseband = signal * cos_2;
    double q_baseband = signal * sin_2;

    // Low-pass filter (simple IIR) to extract phase error
    // Using a simple leaky integrator for the loop filter
    // Narrower bandwidth for better noise rejection on weak signals
    const double lp_alpha = 0.05;
    pll_i_lp = sanitize((1.0 - lp_alpha) * pll_i_lp + lp_alpha * i_baseband);
    pll_q_lp = sanitize((1.0 - lp_alpha) * pll_q_lp + lp_alpha * q_baseband);

    // Phase error = atan2(Q, I) / 2 (divide by 2 because we doubled the frequency)
    // Guard against atan2(0,0) which is 0 but safe
    double phase_error = 0.0;
    if (std::abs(pll_i_lp) > 1e-12 || std::abs(pll_q_lp) > 1e-12) {
        phase_error = std::atan2(pll_q_lp, pll_i_lp) * 0.5;
    }
    phase_error = sanitize(phase_error);

    // Loop filter with clamping
    nco_freq = sanitize(nco_freq + pll_beta * phase_error);
    nco_phase = sanitize(nco_phase + pll_alpha * phase_error + 2.0 * M_PI * nco_freq / fs_in);

    // Wrap phase
    if (nco_phase > M_PI) nco_phase -= 2.0 * M_PI;
    if (nco_phase < -M_PI) nco_phase += 2.0 * M_PI;

    // Update carrier lock status (based on loop filter output magnitude)
    double carrier_mag = std::sqrt(pll_i_lp * pll_i_lp + pll_q_lp * pll_q_lp);
    carrier_mag = sanitize(carrier_mag);
    {
        std::lock_guard<std::mutex> lock(rds_mutex);
        rds_data.carrier_level = carrier_mag;
        rds_data.carrier_locked = (carrier_mag > 0.0005);  // Lower threshold for weak RDS signals
    }

    // Return coherent demodulation: signal * cos(nco_phase)
    return signal * std::cos(nco_phase);
}

double RDSDecoder::clock_recovery(double signal) {
    // Gardner Timing Error Detector with interpolation for high oversampling
    // Standard Gardner at 2 samples/symbol: error = (late - early) * on-time
    // We interpolate early/on-time/late from delay line at high oversampling
    // When timing_phase crosses integer (boundary), make decision on previous mid-symbol
    double sample = sanitize(signal);

    // Store sample in delay line
    delay_line[delay_write] = sample;
    delay_write = (delay_write + 1) % MAX_DELAY;

    // Update timing phase
    timing_phase = sanitize(timing_phase + timing_step);

    // Check for symbol boundary crossing
    if (timing_phase >= 1.0) {
        timing_phase -= 1.0;

        int N = samples_per_halfbit;
        if (N < 4) N = 4;

        // Interpolate samples at optimal instants for Gardner TED
        // At boundary crossing (timing_phase just wrapped):
        // - late sample: current boundary (available now, but near zero)
        // - on-time sample: mid-symbol of PREVIOUS half-bit (at delay N/2)
        // - early sample: mid-symbol of half-bit before that (at delay N)
        int delay_late = delay_write;  // Current sample (just written)
        int delay_on = (delay_write - N/2 - 1) % MAX_DELAY;
        if (delay_on < 0) delay_on += MAX_DELAY;
        int delay_early = (delay_write - N - 1) % MAX_DELAY;
        if (delay_early < 0) delay_early += MAX_DELAY;

        double late = delay_line[delay_late];
        double on_time = delay_line[delay_on];
        double early = delay_line[delay_early];

        // Gardner TED error = (late - early) * on_time
        double error = sanitize((late - early) * on_time);

        // Loop filter (2nd order PI)
        timing_integral = sanitize(timing_integral + timing_beta * error);
        double timing_error = sanitize(timing_alpha * error + timing_integral);

        // Apply timing correction
        timing_phase = sanitize(timing_phase + timing_error);

        // Make half-bit decision on the ON-TIME sample (mid-symbol of previous half-bit)
        // This is the correct sample for the half-bit that just ended
        int hb = on_time > 0.0 ? 0 : 1;

        {
            std::lock_guard<std::mutex> lock(rds_mutex);
            rds_data.clock_locked = true;
        }

        return hb;
    }

    return -1;  // No half-bit ready
}

void RDSDecoder::process_bit(int half_bit) {
    // Differential Manchester (biphase mark) decoding per EN 50067:
    // - Bit value determined by transition at BIT BOUNDARY (comparing hb0 with previous hb1)
    // - Bit = 0: transition at bit boundary (hb0 != previous hb1)
    // - Bit = 1: no transition at bit boundary (hb0 == previous hb1)
    // - There is ALWAYS a transition at mid-bit (hb1 = hb0 ^ 1)
    //
    // Clock recovery at 2375 Hz has 180-degree phase ambiguity:
    // - Alignment 0: half-bit indices 0,2,4... are bit boundaries (hb0), 1,3,5... are mid-bits (hb1)
    // - Alignment 1: half-bit indices 1,3,5... are bit boundaries (hb0), 0,2,4... are mid-bits (hb1)
    //
    // For Alignment 0: bit boundaries at half_bit_count = 0, 2, 4, 6...
    //   bit_n = (hb[2n] == hb[2n-1]) ? 1 : 0, with hb[-1] = 0 (initial state)
    // For Alignment 1: bit boundaries at half_bit_count = 1, 3, 5, 7...
    //   bit_n = (hb[2n+1] == hb[2n]) ? 1 : 0

    if (first_half_bit) {
        // First half-bit: for alignment 0, this IS a bit boundary (compare with initial 0)
        // For alignment 1, this is a mid-bit, store for next boundary comparison
        int bit_align0 = (half_bit == 0) ? 1 : 0;  // Compare with initial state 0
        prev_half_bit_align0 = half_bit;
        prev_half_bit_align1 = half_bit;  // Store for alignment 1's first boundary
        first_half_bit = false;
        half_bit_count = 1;
        feed_phase_tracker(phase_align0, bit_align0);
        return;
    }

    // Alignment 0: boundaries at even half_bit_count (0, 2, 4... but 0 already done, so 2, 4, 6...)
    // Alignment 1: boundaries at odd half_bit_count (1, 3, 5...)
    if ((half_bit_count % 2) == 0) {
        // Even count: alignment 0 boundary (hb0), alignment 1 mid-bit (hb1)
        int bit = (half_bit == prev_half_bit_align0) ? 1 : 0;
        prev_half_bit_align0 = half_bit;
        feed_phase_tracker(phase_align0, bit);
        // For alignment 1, this is a mid-bit, just store it
        prev_half_bit_align1 = half_bit;
    } else {
        // Odd count: alignment 1 boundary (hb0), alignment 0 mid-bit (hb1)
        int bit = (half_bit == prev_half_bit_align1) ? 1 : 0;
        prev_half_bit_align1 = half_bit;
        feed_phase_tracker(phase_align1, bit);
        // For alignment 0, this is a mid-bit, just store it
        prev_half_bit_align0 = half_bit;
    }

    half_bit_count++;

    // Decide which alignment to use based on valid block count
    if (active_phase == -1) {
        if (phase_align0.valid_blocks > phase_align1.valid_blocks + 2) {
            active_phase = 0;
        } else if (phase_align1.valid_blocks > phase_align0.valid_blocks + 2) {
            active_phase = 1;
        }
    }
}

void RDSDecoder::feed_phase_tracker(PhaseTracker& pt, int bit) {
    pt.block26 = (pt.block26 << 1) | static_cast<uint32_t>(bit);
    pt.block_bits++;
    
    if (pt.block_bits >= 26) {
        check_sync_phase(pt);
        pt.block26 = 0;
        pt.block_bits = 0;
    }
}

void RDSDecoder::check_sync_phase(PhaseTracker& pt) {
    // The 26-bit block: 16 data bits (bits 25-10) + 10 check bits (bits 9-0)
    uint16_t syndrome = compute_syndrome(pt.block26);
    int offset_idx = identify_offset(syndrome);

    if (offset_idx >= 0) {
        // Valid block found - extract 16-bit data (bits 25-10)
        uint16_t data = static_cast<uint16_t>(pt.block26 >> 10);
        pt.valid_blocks++;
        pt.crc_errors = 0;  // Reset error count on valid block

        switch (offset_idx) {
            case 0:  // Offset A - Block 1
                pt.sync_state = 1;
                pt.blocks_collected = 1;
                pt.block_data[0] = data;
                break;
            case 1:  // Offset B - Block 2
                if (pt.sync_state == 1) {
                    pt.block_data[1] = data;
                    pt.blocks_collected = 2;
                    pt.sync_state = 2;
                } else {
                    pt.sync_state = 0; pt.blocks_collected = 0;
                }
                break;
            case 2:  // Offset C - Block 3
            case 4:  // Offset C' - Block 3'
                if (pt.sync_state == 2) {
                    pt.block_data[2] = data;
                    pt.blocks_collected = 3;
                    pt.sync_state = 3;
                } else {
                    pt.sync_state = 0; pt.blocks_collected = 0;
                }
                break;
            case 3:  // Offset D - Block 4
            case 5:  // Offset E - Block 4'
                if (pt.sync_state == 3) {
                    pt.block_data[3] = data;
                    pt.blocks_collected = 4;

                    // Decode complete group
                    decode_group(pt.block_data);

                    pt.sync_state = 0;
                    pt.blocks_collected = 0;
                } else {
                    pt.sync_state = 0; pt.blocks_collected = 0;
                }
                break;
        }
    } else {
        pt.crc_errors++;
        // Reset sync state on too many consecutive CRC errors
        if (pt.crc_errors > 10) {
            pt.sync_state = 0;
            pt.blocks_collected = 0;
        }
    }
}

// Keep old check_sync for compatibility (not used now)
void RDSDecoder::check_sync(uint32_t block26) {
    (void)block26;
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

    {
        std::lock_guard<std::mutex> lock(rds_mutex);
        rds_data.rds_lock = lock_counter > 10;
        rds_data.blocks_decoded = lock_counter;
        rds_data.crc_errors = error_counter;
        rds_data.sync_locked = lock_counter > 10;
        rds_data.valid_blocks = lock_counter;
    }
}

void RDSDecoder::decode_group(const std::array<uint16_t, 4>& blocks) {
    // Check CRC for all blocks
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