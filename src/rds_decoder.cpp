#include "rds_decoder.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

RDSDecoder::RDSDecoder(double sample_rate) : fs_in(sample_rate) {
    design_bandpass(RDS_SUBCARRIER_HZ, RDS_SUBCARRIER_BW, fs_in);

    // Timing recovery step for 2375 half-bits/sec (Manchester half-bit rate) at fs_in
    // samples per half-bit = fs_in / RDS_HALF_BAUD_RATE
    timing_step = RDS_HALF_BAUD_RATE / fs_in;

    // PLL parameters for 57 kHz carrier recovery
    // Squaring loop: need wider bandwidth to acquire, then narrow to track
    pll_alpha = 0.05;   // Increased for faster acquisition
    pll_beta = 0.005;   // Increased for faster acquisition

    // Manchester phase tracking: try both even/odd half-bit starts
    manchester_phase = 0;
    manchester_phase_valid = false;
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
    last_sample = 0.0;
    mid_sample = 0.0;
    half_bit_buffer[0] = half_bit_buffer[1] = 0;
    half_bit_idx = 0;
    bit_buffer.clear();
    sync_state = 0;
    blocks_collected = 0;
    current_block26 = 0;
    current_block_bits = 0;
    lock_counter = 0;
    error_counter = 0;
    manchester_phase = 0;
    manchester_phase_valid = false;
    bp_filter1.reset();
    bp_filter2.reset();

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

    static int debug_counter = 0;
    debug_counter += num_samples;

    for (int i = 0; i < num_samples; ++i) {
        double sample = discriminator_out[i];

        // 1. Bandpass filter around 57 kHz (cascaded biquads)
        double bp_out = bp_filter2.process(bp_filter1.process(sample));
        bp_rms += bp_out * bp_out;
        bp_count++;

        // 2. PLL for 57 kHz subcarrier recovery (squaring loop)
        double pll_out = pll_process(bp_out);

        // 3. Clock recovery and BPSK demodulation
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
    // Wider bandwidth for acquisition
    const double lp_alpha = 0.2;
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
        rds_data.carrier_locked = (carrier_mag > 0.01);  // Adjusted threshold for real-world signals
    }

    // Return coherent demodulation: signal * cos(nco_phase)
    return signal * std::cos(nco_phase);
}

double RDSDecoder::clock_recovery(double signal) {
    // Gardner Timing Error Detector for BPSK at 2 samples per half-bit (Manchester)
    double sample = sanitize(signal);

    double s0 = sanitize(last_sample);
    double s1 = sample;
    double s_mid = sanitize(mid_sample);

    // Gardner TED: error = (s1 - s0) * s_mid
    double error = sanitize((s1 - s0) * s_mid);

    // Update timing phase
    timing_phase = sanitize(timing_phase + timing_step + timing_alpha * error);

    mid_sample = sample;
    last_sample = sample;

    // Output HALF-BIT when timing phase crosses 1.0 (2375 Hz half-bit rate)
    if (timing_phase >= 1.0) {
        timing_phase -= 1.0;
        {
            std::lock_guard<std::mutex> lock(rds_mutex);
            rds_data.clock_locked = true;
        }
        // Return raw half-bit value (0 or 1) at 2375 Hz
        return sample > 0.0 ? 1 : 0;
    }

    return -1;  // No half-bit ready
}

void RDSDecoder::process_bit(int half_bit) {
    // Manchester/biphase decoding: pair consecutive half-bits to get bits
    // Manchester encoding: transition at start of bit = 1, no transition = 0
    // In differential Manchester: bit = half_bit[0] ^ half_bit[1]
    
    // Store half-bits in buffer
    half_bit_buffer[half_bit_idx] = half_bit;
    half_bit_idx = 1 - half_bit_idx;  // Toggle 0 <-> 1
    
    // When we have a pair, decode the Manchester bit
    if (half_bit_idx == 0) {
        // Try both Manchester phases (even/odd half-bit alignment)
        int bit_even = half_bit_buffer[0] ^ half_bit_buffer[1];
        int bit_odd = half_bit_buffer[1] ^ half_bit_buffer[0];  // equivalent but for phase tracking
        
        // If phase not yet determined, try both and track CRC success rate
        if (!manchester_phase_valid) {
            // Process both phases in parallel (using two block accumulators)
            // For simplicity, alternate or pick based on early CRC results
            // Here we just use bit_even initially and will flip if CRCs fail
            int bit = bit_even;
            
            // Build 26-bit blocks
            current_block26 = (current_block26 << 1) | static_cast<uint32_t>(bit);
            current_block_bits++;
            
            if (current_block_bits >= 26) {
                check_sync(current_block26);
            }
        } else {
            // Use validated phase
            int bit = (manchester_phase == 0) ? (half_bit_buffer[0] ^ half_bit_buffer[1])
                                               : (half_bit_buffer[1] ^ half_bit_buffer[0]);
            
            current_block26 = (current_block26 << 1) | static_cast<uint32_t>(bit);
            current_block_bits++;
            
            if (current_block_bits >= 26) {
                check_sync(current_block26);
            }
        }
    }
}

void RDSDecoder::check_sync(uint32_t block26) {
    // The 26-bit block: 16 data bits (bits 25-10) + 10 check bits (bits 9-0)
    uint16_t syndrome = compute_syndrome(block26);
    int offset_idx = identify_offset(syndrome);

    if (offset_idx >= 0) {
        // Valid block found - extract 16-bit data (bits 25-10)
        uint16_t data = static_cast<uint16_t>(block26 >> 10);

        // Validate Manchester phase: if we get consistent offset sequence, phase is correct
        if (!manchester_phase_valid && blocks_collected > 0) {
            // Check if offsets follow expected sequence A->B->C/C'->D/E
            bool sequence_ok = false;
            if (blocks_collected == 1 && offset_idx == 1) sequence_ok = true;  // A -> B
            if (blocks_collected == 2 && (offset_idx == 2 || offset_idx == 4)) sequence_ok = true;  // B -> C/C'
            if (blocks_collected == 3 && (offset_idx == 3 || offset_idx == 5)) sequence_ok = true;  // C/C' -> D/E
            
            if (sequence_ok) {
                manchester_phase_valid = true;
                manchester_phase = 0;  // even phase is correct
            } else if (blocks_collected >= 3) {
                // Too many failures, try flipping phase on next reset
                // For now just reset and let it re-acquire
            }
        }

        switch (offset_idx) {
            case 0:  // Offset A - Block 1
                sync_state = 1;
                blocks_collected = 1;
                block_data[0] = data;
                break;
            case 1:  // Offset B - Block 2
                if (sync_state == 1) {
                    block_data[1] = data;
                    blocks_collected = 2;
                    sync_state = 2;
                } else {
                    sync_state = 0; blocks_collected = 0;
                }
                break;
            case 2:  // Offset C - Block 3
            case 4:  // Offset C' - Block 3'
                if (sync_state == 2) {
                    block_data[2] = data;
                    blocks_collected = 3;
                    sync_state = 3;
                } else {
                    sync_state = 0; blocks_collected = 0;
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
                } else {
                    sync_state = 0; blocks_collected = 0;
                }
                break;
        }
    } else {
        // No valid offset - might be wrong Manchester phase
        if (!manchester_phase_valid && blocks_collected > 0) {
            // Could flip phase here, but for now just continue searching
        }
        // Don't reset on every failure - let the sync state machine handle it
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