// The A/D input: the host's audio to what the board's A/D converter (the PCM1800, IC807 -> the SPF) delivers: 44.1 kHz stereo,
// signed 16 bit.  A windowed-sinc sample-rate converter (Blackman, 32 lobes), with its pass band at 0.454 fs as the A/D converter's
// digital filter (the DAC model's pass band, DacModel.h) and REC VOL's gain in front of it; a host at 44.1 kHz passes straight through.
// The converter's own filter and delay are not modelled beyond that.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aseries {

class AdcIn {
public:
    static constexpr double kOutRate = 44100.0;

    void prepare(double host_rate)
    {
        rate_ = host_rate;
        step_ = host_rate / kOutRate;                                // host samples per output frame
        const double fc = std::min(0.454 * kOutRate, 0.45 * host_rate) / host_rate;   // cut-off, in cycles per host sample
        half_ = std::max(8.0, kLobes / (2 * fc));                    // half-width in host samples: 32 zero crossings each side
        kern_.assign(size_t(half_ * kRes) + 2, 0.0f);
        for (size_t i = 0; i < kern_.size(); i++) {
            const double x = double(i) / kRes;
            const double w = x >= half_ ? 0.0 : 0.42 + 0.5 * std::cos(M_PI * x / half_) + 0.08 * std::cos(2 * M_PI * x / half_);
            const double a = 2 * fc * x;
            kern_[i] = float(2 * fc * (a < 1e-9 ? 1.0 : std::sin(M_PI * a) / (M_PI * a)) * w);
        }
        reset();
    }
    double rate() const { return rate_; }
    void reset() { for (auto& b : buf_) b.clear(); pos_ = 0; started_ = false; }

    // n host frames (l, r; r may equal l) with the gain applied, appended to out as interleaved frames at 44.1 kHz.
    void process(const float* l, const float* r, int n, float gain, std::vector<int16_t>& out)
    {
        auto to16 = [&](float v) { return int16_t(std::clamp(std::lround(v * gain * 32767.0f), -32768L, 32767L)); };
        if (std::fabs(rate_ - kOutRate) < 0.5) {
            for (int i = 0; i < n; i++) { out.push_back(to16(l[i])); out.push_back(to16(r[i])); }
            return;
        }
        buf_[0].insert(buf_[0].end(), l, l + n);
        buf_[1].insert(buf_[1].end(), r, r + n);
        const long w = long(std::ceil(half_));
        if (!started_) { pos_ = 0; started_ = true; }
        // an output frame at host position pos_ needs samples floor(pos_) - w + 1 .. floor(pos_) + w
        while (long(pos_) + w - base_ < long(buf_[0].size())) {
            const long c = long(std::floor(pos_));
            float acc[2] = {};
            for (long k = c - w + 1; k <= c + w; k++) {
                const double x = std::fabs(double(k) - pos_) * kRes;
                const size_t xi = size_t(x);
                if (xi + 1 >= kern_.size()) continue;
                const float h = kern_[xi] + (kern_[xi + 1] - kern_[xi]) * float(x - double(xi));
                const long idx = k - base_;
                if (idx < 0) continue;                               // (before the start: silence)
                acc[0] += h * buf_[0][size_t(idx)];
                acc[1] += h * buf_[1][size_t(idx)];
            }
            out.push_back(to16(acc[0]));
            out.push_back(to16(acc[1]));
            pos_ += step_;
        }
        // drop what no later frame needs
        const long keep_from = long(std::floor(pos_)) - w + 1;
        if (keep_from - base_ > 4096) {
            const long drop = keep_from - base_;
            for (auto& b : buf_) b.erase(b.begin(), b.begin() + drop);
            base_ += drop;
        }
    }

private:
    static constexpr double kLobes = 32, kRes = 256;
    double rate_ = 44100, step_ = 1, half_ = 16, pos_ = 0;
    long base_ = 0;                                                  // the host sample number of buf_[.][0]
    bool started_ = false;
    std::vector<float> kern_;
    std::vector<float> buf_[2];
};

}  // namespace aseries
