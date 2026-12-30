// Pitch correction engine, header-only C++17, no dependencies.
//
// Pipeline (per sample):
//   input -> ring buffer (N = fs/20 rounded to a multiple of hop)
//         -> every `hop` samples: pitch detector (period T, in samples)
//         -> ratio = 2^((shift + transpose) / 12), shift = nearest scale note
//            minus current note, smoothed by a one-pole filter
//         -> three-head reader (A/B/C) that jumps by one period T and
//            cross-fades between heads, with windowed-sinc interpolated reads.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace jul {

constexpr double kPi = 3.14159265358979323846;

// Radix-2 complex FFT, in place.
class FFT {
public:
    using cpx = std::complex<double>;
    explicit FFT(size_t n = 2) { resize(n); }

    void resize(size_t n) {
        n_ = 1;
        while (n_ < std::max<size_t>(n, 2)) n_ <<= 1;
        tw_.resize(n_ / 2);
        for (size_t i = 0; i < n_ / 2; ++i) tw_[i] = std::polar(1.0, -2.0 * kPi * double(i) / double(n_));
        rev_.assign(n_, 0);
        size_t bits = 0;
        while ((size_t(1) << bits) < n_) ++bits;
        for (size_t i = 0; i < n_; ++i) {
            size_t r = 0;
            for (size_t b = 0; b < bits; ++b)
                if (i & (size_t(1) << b)) r |= size_t(1) << (bits - 1 - b);
            rev_[i] = r;
        }
    }
    size_t size() const { return n_; }

    void forward(std::vector<cpx>& x) const {
        for (size_t i = 0; i < n_; ++i)
            if (i < rev_[i]) std::swap(x[i], x[rev_[i]]);
        for (size_t len = 2; len <= n_; len <<= 1) {
            const size_t step = n_ / len;
            for (size_t i = 0; i < n_; i += len)
                for (size_t j = 0; j < len / 2; ++j) {
                    const cpx u = x[i + j];
                    const cpx v = x[i + j + len / 2] * tw_[j * step];
                    x[i + j] = u + v;
                    x[i + j + len / 2] = u - v;
                }
        }
    }

private:
    size_t n_ = 0;
    std::vector<cpx> tw_;
    std::vector<size_t> rev_;
};

// Voice ranges in Hz. The widest one is the default.
struct VoiceRange { double minHz, maxHz; };
constexpr VoiceRange kVoiceRanges[4] = {{60.0, 600.0}, {110.0, 800.0}, {160.0, 1200.0}, {60.0, 1600.0}};

// Pitch detector. Works on the input decimated by 4 (sum of 4 samples) and
// refines the period at full rate.
//
// Differences from textbook autocorrelation:
//   * the "autocorrelation" is the cosine transform of the MAGNITUDE spectrum
//     |X(k)| (not the power spectrum), computed on a (1 - cos) window
//   * lag weighting w2[i] = 1 + 4 (1 - cos(pi i / (2 L)))
//   * 5-point Hann smoothing, then octave correction
//     x[i] -= min(0.5 x[i], 0.125 (x[i/2] + x[(i+1)/2]))
struct PitchResult {
    double period = 0.0;      // in samples at the input rate (0 when nothing found)
    double confidence = 0.0;  // 0..1
    bool valid = false;       // false on silence: the caller keeps the previous period
};

class PitchDetector {
public:
    static constexpr int kDec = 4;

    PitchDetector(double sampleRate, double minHz, double maxHz) : fs_(sampleRate) {
        const double maxP = sampleRate / minHz;
        const double minP = sampleRate / maxHz;
        maxLag_ = size_t(maxP * 0.25);
        minLag_ = size_t((minP + 3.0) * 0.25);
        if (minLag_ < 2) minLag_ = 2;
        // window of 1.8 longest periods (decimated), FFT size = next power of two >= L + maxLag
        L_ = size_t(std::lround(1.8 * double(maxLag_)));
        fftN_ = 1;
        while (fftN_ < L_ + maxLag_ + 1) fftN_ <<= 1;
        fft_.resize(fftN_);
        buf_.assign(fftN_, FFT::cpx(0, 0));

        win_.resize(L_);
        for (size_t i = 0; i < L_; ++i) win_[i] = 1.0 - std::cos(2.0 * kPi * (double(i) + 0.5) / double(L_));
        w2_.resize(maxLag_ + 1);
        for (size_t i = 0; i <= maxLag_; ++i) w2_[i] = 1.0 + 4.0 * (1.0 - std::cos(kPi * double(i) / (2.0 * double(L_))));
        r_.assign(maxLag_ + 1, 0.0);
        sm_.assign(maxLag_ + 1, 0.0);
        seg_.assign(L_, 0.0);
    }

    size_t windowDecimated() const { return L_; }
    size_t minLag() const { return minLag_; }
    size_t maxLag() const { return maxLag_; }

    // dec    : decimated ring buffer (sum of 4), size ringD
    // newest : index of the newest (possibly partial) decimated sample
    // raw    : raw ring buffer, size ringN; rawNewest = index of the newest raw sample
    PitchResult process(const float* dec, size_t ringD, size_t newest, const float* raw, size_t ringN,
                        size_t rawNewest) {
        PitchResult res;

        // 1. windowed segment: the L most recent decimated samples
        size_t start = (newest + ringD + 1 - L_) % ringD;
        for (size_t j = 0; j < L_; ++j) {
            const double v = double(dec[(start + j) % ringD]) * win_[j];
            seg_[j] = v;
            buf_[j] = FFT::cpx(v, 0.0);
        }
        for (size_t j = L_; j < fftN_; ++j) buf_[j] = FFT::cpx(0, 0);

        // 2. magnitude spectrum, then its cosine transform through a second FFT (real, even input)
        fft_.forward(buf_);
        const size_t half = fftN_ / 2;
        std::vector<double>& m = mag_;
        m.resize(half + 1);
        for (size_t k = 0; k <= half; ++k) m[k] = std::abs(buf_[k]);
        for (size_t k = 0; k <= half; ++k) buf_[k] = FFT::cpx(m[k], 0.0);
        for (size_t k = 1; k < half; ++k) buf_[fftN_ - k] = FFT::cpx(m[k], 0.0);
        fft_.forward(buf_);
        for (size_t t = 0; t <= maxLag_; ++t) r_[t] = 0.5 * buf_[t].real() * w2_[t];
        const double r0 = r_[0];

        // energy gate
        if (!(r0 >= 1e-4)) return res;

        // 3. 5-point Hann smoothing with mirrored edges
        static const double h[5] = {0.03819660112501051, 0.2618033988749895, 0.4, 0.2618033988749895, 0.03819660112501051};
        const long last = long(maxLag_);
        for (long i = 0; i <= last; ++i) {
            double s = 0.0;
            for (int k = -2; k <= 2; ++k) {
                long j = i + k;
                if (j < 0) j = -j;
                if (j > last) j = 2 * last - j;
                s += h[k + 2] * r_[size_t(j)];
            }
            sm_[size_t(i)] = s;
        }

        // 4. skip the initial falling slope (bounded by the middle of the lag range)
        size_t k = 0;
        const size_t bound = (minLag_ + maxLag_) / 2;
        while (k + 1 < bound && sm_[k] > sm_[k + 1]) ++k;
        const size_t first = std::max(k, minLag_);
        if (first >= maxLag_) return res;

        // 5. octave correction, from the highest lag down so lower lags are still untouched
        for (size_t i = maxLag_; i + 1 > first && i > 0; --i) {
            const double a = 0.5 * sm_[i];
            const double b = 0.125 * (sm_[i / 2] + sm_[(i + 1) / 2]);
            const double mn = std::min(a, b);
            if (mn > 0.0) sm_[i] -= mn;
        }

        // 6. global maximum
        size_t c = first;
        for (size_t i = first; i <= maxLag_; ++i)
            if (sm_[i] > sm_[c]) c = i;

        // 7. confidence
        double conf = (r_[c] - 0.01 * r0) / (0.99 * r0);
        conf = std::min(1.0, std::max(0.0, conf));

        // 8. full-rate refinement: dot products of the newest M samples at lags 4(c-1) .. 4(c+1),
        //    then a parabola through the best three
        const size_t M = L_ * kDec;
        double dots[2 * kDec + 1];
        for (int kk = 0; kk <= 2 * kDec; ++kk) {
            const long tau = static_cast<long>(kDec) * (static_cast<long>(c) - 1) + kk;
            double acc = 0.0;
            for (size_t j = 0; j < M; ++j) {
                const double a = raw[(rawNewest + ringN - j) % ringN];
                const double b = raw[(rawNewest + ringN * 2 - j - size_t(tau)) % ringN];
                acc += a * b;
            }
            dots[kk] = acc;
        }
        int best = 0;
        for (int kk = 1; kk <= 2 * kDec; ++kk)
            if (dots[kk] > dots[best]) best = kk;

        auto parab = [](double y0, double y1, double y2) {
            const double den = 2.0 * y1 - y0 - y2;
            if (den == 0.0) return 0.0;
            return std::max(-1.0, std::min(1.0, (y2 - y0) / (2.0 * den)));
        };
        double T;
        if (best == 0 || best == 2 * kDec) {
            double lagDec = double(c);
            if (c > minLag_ && c < maxLag_) lagDec += parab(r_[c - 1], r_[c], r_[c + 1]);
            T = lagDec * kDec;
        } else {
            const long lagInt = static_cast<long>(kDec) * (static_cast<long>(c) - 1) + best;
            T = double(lagInt);
            // intentionally compares the full-rate lag with the decimated-domain limits
            if (lagInt > long(minLag_) && lagInt < long(maxLag_))
                T += parab(dots[best - 1], dots[best], dots[best + 1]);
        }
        res.period = T;
        res.confidence = conf;
        res.valid = true;
        return res;
    }

private:
    double fs_;
    size_t minLag_ = 0, maxLag_ = 0, L_ = 0, fftN_ = 0;
    FFT fft_;
    std::vector<FFT::cpx> buf_;
    std::vector<double> win_, w2_, r_, sm_, seg_, mag_;
};

// Scale quantizer: 12-bit mask relative to the root note (bit i = i semitones above the root).
class ScaleQuantizer {
public:
    static constexpr uint16_t kChromatic = 0xFFF;
    static constexpr uint16_t kMajor = (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11);
    static constexpr uint16_t kMinor = (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10);

    void setRoot(int pitchClass) { root_ = ((pitchClass % 12) + 12) % 12; }  // 0 = C
    void setMask(uint16_t mask) { mask_ = mask & 0xFFF; }
    bool empty() const { return mask_ == 0; }

    bool allowed(int midiNote) const {
        const int rel = (((midiNote - root_) % 12) + 12) % 12;
        return (mask_ >> rel) & 1;
    }

    // x = semitones above the reference A (1760 Hz by default).
    // x is folded upward into [-0.5, 11.5), the 12 notes k = 0..11 (k = 0 is A) are searched with an
    // initial distance limit of 12, and on a tie the higher note wins.
    // Returns false if no allowed note is found.
    bool shiftFor(double x, double& shift) const {
        while (x < -0.5) x += 12.0;
        double best = 12.0;
        int bi = -1;
        for (int k = 0; k < 12; ++k) {
            const int pc = (9 + k) % 12;  // pitch class of note k (A = 9)
            if (!allowed(pc)) continue;
            const double d = std::fabs(x - double(k));
            if (d <= best) { best = d; bi = k; }
        }
        if (bi < 0) return false;
        shift = double(bi) - x;
        return true;
    }
private:
    int root_ = 0;
    uint16_t mask_ = kChromatic;
};

// Complete pitch correction engine.
// Head positions, ratio and shift are stored as float on purpose: it keeps
// long runs numerically stable and reproducible.
class PitchCorrector {
public:
    explicit PitchCorrector(double sampleRate, int voiceType = 3) : fs_(sampleRate) {
        refT_ = float(sampleRate / 1760.0);
        buildSinc();
        setVoiceType(voiceType);
        setRetuneTimeMs(0.0);
    }

    // ---- parameters -----------------------------------------------------------
    void setVoiceType(int type) {  // reallocates: not real-time safe
        type = std::min(3, std::max(0, type));
        configure(kVoiceRanges[type].minHz, kVoiceRanges[type].maxHz);
    }
    void configure(double minHz, double maxHz) {
        minP_ = std::lround(fs_ / maxHz);
        maxP_ = std::lround(fs_ / minHz);
        // hop = 2^round(log2(0.0008 fs)); ring = fs/20 rounded down to a multiple of hop
        hop_ = 1;
        while (double(hop_) * 1.41421356237 < 0.0008 * fs_) hop_ <<= 1;
        detector_ = PitchDetector(fs_, minHz, maxHz);
        L_ = detector_.windowDecimated();
        X_ = size_t((3 * minP_) >> 2);
        if (X_ < 2) X_ = 2;
        N_ = (size_t(std::lround(fs_ / 20.0)) / hop_) * hop_;
        N_ = ((N_ + 3) / 4) * 4;
        ring_.assign(N_, 0.0f);
        dec_.assign(N_ / 4, 0.0f);
        buildFade();
        reset();
    }
    // Retune time in ms. 0 = instant (hard robotic effect), larger = slower glide.
    void setRetuneTimeMs(double ms) {
        const double t = ms * 0.001;
        coef_ = t > 0.0 ? float(1.0 - std::exp(-1.0 / (t * fs_))) : 1.0f;
    }
    void setTransposeSemitones(double s) { transposeGain_ = float(std::exp2(s / 12.0)); }
    void setReferencePitch(double a4Hz) { refT_ = float(fs_ / (4.0 * a4Hz)); }
    // Scale: root pitch class (0 = C ... 11 = B) and a 12-bit mask relative to the root.
    void setRoot(int pitchClass) { quant_.setRoot(pitchClass); }
    void setScaleMask(uint16_t mask) { quant_.setMask(mask); }
    void setCorrectionEnabled(bool on) { enabled_ = on; }

    void reset() {
        std::fill(ring_.begin(), ring_.end(), 0.0f);
        std::fill(dec_.begin(), dec_.end(), 0.0f);
        pos_ = 0;
        T_ = 80.0f;
        detPeriod_ = 32.0;
        shift_ = 0.0f;
        ratio_ = 0.0f;                    // set on the first processed sample
        A_ = B_ = float(N_ - 6);          // reader starts 6 samples before the wrap point
        C_ = float(N_ - 6 - X_);
        lastConf_ = 0.0;
    }

    // Full engine state, to resume processing from a known point.
    struct State {
        size_t pos = 0;
        float A = 0, B = 0, C = 0, T = 80, detPeriod = 32, shift = 0, ratio = 0;
        std::vector<float> ring, dec;
    };
    bool setState(const State& s) {
        if (s.ring.size() != N_ || s.dec.size() != N_ / 4) return false;
        ring_ = s.ring; dec_ = s.dec;
        pos_ = s.pos; A_ = s.A; B_ = s.B; C_ = s.C; T_ = s.T;
        detPeriod_ = double(s.detPeriod); shift_ = s.shift; ratio_ = s.ratio;
        return true;
    }

    // Parameters derived from the sample rate and the voice range.
    struct Params { size_t ring, hop, fade, window, minLag, maxLag; long minPeriod, maxPeriod; };
    Params params() const {
        return {N_, hop_, X_, L_, detector_.minLag(), detector_.maxLag(), minP_, maxP_};
    }

    double latencySamples() const { return dmin(); }
    double lastPeriod() const { return T_; }
    double lastConfidence() const { return lastConf_; }
    double currentShift() const { return shift_; }

    // ---- processing -----------------------------------------------------------
    float processSample(float in) {
        ring_[pos_] = in;
        const size_t g = pos_ >> 2;  // decimation by 4 (sum)
        if ((pos_ & 3) == 0) dec_[g] = in; else dec_[g] += in;

        if (pos_ % hop_ == 0) detect(g);
        computeRatio();
        const float out = readHeads();
        if (++pos_ >= N_) pos_ = 0;
        return out;
    }

    void process(const float* in, float* out, size_t n) {
        for (size_t i = 0; i < n; ++i) out[i] = processSample(in[i]);
    }

private:
    // distance (in samples) the reader keeps behind the write pointer: 2 L + X + 7
    double dmin() const { return double(2 * L_ + X_ + 7); }

    void detect(size_t newestDec) {
        const PitchResult r = detector_.process(dec_.data(), dec_.size(), newestDec, ring_.data(), N_, pos_);
        lastConf_ = r.confidence;
        // On a silent frame the previous period is kept; it is clamped to the voice range every time.
        if (r.valid) detPeriod_ = r.period;
        T_ = float(std::min(double(maxP_), std::max(double(minP_), detPeriod_)));
    }

    void computeRatio() {
        float target = 0.0f;
        if (enabled_) {
            const double x = 12.0 * std::log2(double(refT_) / double(T_));  // semitones above the reference A
            double s = 0.0;
            if (quant_.shiftFor(x, s)) target = float(s);
        }
        shift_ += coef_ * (target - shift_);
        ratio_ = float(std::exp2(double(shift_) / 12.0)) * transposeGain_;
    }

    // Three-head reader. A is the main head; on a jump B keeps the old position of A and the output
    // cross-fades from B to A over X samples. C marks where the last jump happened.
    float readHeads() {
        const double N = double(N_);
        const double T = double(T_);
        const double r = double(ratio_);
        const double X = double(X_);
        auto wrapN = [&](double v) { v = std::fmod(v, N); return v < 0 ? v + N : v; };
        auto sgn = [&](double d) { d = std::fmod(d + N * 0.5, N); if (d < 0) d += N; return d - N * 0.5; };

        const double w = double(pos_);  // index of the sample just written
        const double dA = wrapN(w - double(A_));
        const double p0 = sgn(double(A_) - double(C_));
        const double dmn = dmin();
        bool jumped = false;
        // jump by one period when A drifts out of [dmin, dmin + T], only if no cross-fade is running
        if ((p0 <= 0.0 || p0 >= X) && (dA < dmn || dA > dmn + T)) {
            const double newA = dA < dmn ? double(A_) - T : double(A_) + T;
            B_ = A_;
            A_ = float(wrapN(newA));
            C_ = A_;
            jumped = true;
        }
        const double p = sgn(double(A_) - double(C_));
        const double aVal = readAt(double(A_));
        double out;
        if (jumped || (p > 0.0 && p < X)) {
            const double bVal = readAt(double(B_));
            out = bVal + fadeAt(X - 1.0 - p) * (aVal - bVal);
        } else {
            out = aVal;
        }
        A_ = float(wrapN(double(A_) + r));
        B_ = float(wrapN(double(B_) + r));
        // C stays in place until it is X + 1 + r behind A, then it is dragged along
        const double gap = sgn(double(A_) - double(C_));
        if (!jumped && gap > X + 1.0 + r) C_ = float(wrapN(double(A_) - (X + 1.0 + r)));
        return float(out);
    }

    double readAt(double pos) const {
        const double fl = std::floor(pos);
        const double frac = pos - fl;
        const long i0 = long(fl);
        const int ph = int(frac * 4096.0 + 0.5);
        auto at = [&](long i) { return double(ring_[size_t(((i % long(N_)) + long(N_)) % long(N_))]); };
        if (ph == 0) return at(i0);
        if (ph == 4096) return at(i0 + 1);
        const float* h = &sinc_[size_t(ph) * 8];
        double acc = 0.0;
        for (int k = 0; k < 8; ++k) acc += double(h[k]) * at(i0 - 3 + k);
        return acc;
    }

    double fadeAt(double idx) const {
        if (idx <= -1.0) return 1.0;
        if (idx < 0.0) return 1.0 + (fade_[0] - 1.0) * (idx + 1.0);
        if (idx >= double(X_)) return 0.0;
        const size_t i = size_t(std::floor(idx));
        const double f = idx - double(i);
        const double a = fade_[i];
        const double b = i + 1 < X_ ? fade_[i + 1] : 0.0;
        return a + (b - a) * f;
    }

    void buildFade() {
        fade_.resize(X_);
        for (size_t i = 0; i < X_; ++i)
            fade_[i] = 0.5 + 0.5 * std::cos(kPi * (double(i) + 0.5) / double(X_));
    }

    // Kaiser (beta 12) windowed sinc, 8 taps, 4096 phases, normalized to unit sum.
    void buildSinc() {
        auto i0 = [](double x) {
            double s = 1.0, t = 1.0;
            for (int k = 1; t > 1e-15; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; }
            return s;
        };
        sinc_.assign(size_t(4097) * 8, 0.0f);
        const double i0b = i0(12.0);
        for (int p = 1; p < 4096; ++p) {
            const double frac = double(p) / 4096.0;
            double h[8], sum = 0.0;
            for (int k = 0; k < 8; ++k) {
                const double x = double(k - 3) - frac;
                const double s = std::fabs(x) < 1e-12 ? 1.0 : std::sin(kPi * x) / (kPi * x);
                const double r = x / 4.0;
                const double w = std::fabs(r) < 1.0 ? i0(12.0 * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b : 0.0;
                h[k] = s * w;
                sum += h[k];
            }
            for (int k = 0; k < 8; ++k) sinc_[size_t(p) * 8 + size_t(k)] = float(h[k] / sum);
        }
    }

    double fs_;
    PitchDetector detector_{48000.0, 60.0, 1600.0};
    ScaleQuantizer quant_;
    long minP_ = 30, maxP_ = 800;
    size_t hop_ = 32, L_ = 360, X_ = 22, N_ = 2400, pos_ = 0;
    std::vector<float> ring_, dec_, sinc_;
    std::vector<double> fade_;

    float coef_ = 1.0f, transposeGain_ = 1.0f, refT_ = 27.2727f;
    float T_ = 80.0f, shift_ = 0.0f, ratio_ = 0.0f;
    float A_ = 0.0f, B_ = 0.0f, C_ = 0.0f;
    double lastConf_ = 0.0, detPeriod_ = 32.0;
    bool enabled_ = true;
};

}  // namespace jul
