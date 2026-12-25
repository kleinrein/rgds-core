// Sound for a game that runs below its own speed. Such a game makes too little sound for the time that passes, and the
// gaps are heard as crackle. This plays it a little slower at the same pitch (WSOLA: short pieces, each joined to the
// last where the two look most alike). At speed 1 the samples pass through unchanged.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace play {

class TimeStretch {
public:
    explicit TimeStretch(unsigned rate)
        : rate_(rate), overlap_(rate * 8 / 1000), piece_(rate * 40 / 1000), seek_(rate * 14 / 1000) {}

    void put(const int16_t* samples, size_t frames) { in_.insert(in_.end(), samples, samples + frames * 2); }

    // Seconds of the game's sound that were put in and not yet played out.
    double waiting() const { return std::max(0.0, double(in_.size() / 2) - at_) / rate_; }

    // Appends the sound that is ready, `speed` seconds of the game's for each second of output.
    void take(double speed, std::vector<int16_t>& out) {
        const bool same = std::abs(speed - 1) < 1e-6;
        while (true) {
            const size_t frames = in_.size() / 2;
            const size_t from = same && joined_ ? next_ : size_t(at_);
            if (from + (same ? 0 : seek_) + piece_ > frames) {
                break;
            }
            const size_t start = !joined_ || same ? from : from + best(from);
            const int16_t* piece = &in_[start * 2];
            const size_t body = piece_ - overlap_;
            for (size_t i = 0; i < body; ++i) {
                for (size_t c = 0; c < 2; ++c) {
                    int value = piece[i * 2 + c];
                    if (joined_ && i < overlap_) {
                        const int old = tail_[i * 2 + c];
                        value = old + (value - old) * int(i) / int(overlap_);
                    }
                    out.push_back(int16_t(value));
                }
            }
            tail_.assign(piece + body * 2, piece + piece_ * 2);
            joined_ = true;
            next_ = start + body; // where the tail's own sound goes on
            at_ = same ? double(next_) : double(from) + (at_ - std::floor(at_)) + double(body) * speed;
            // what lies before both places is done with
            if (const size_t done = std::min({next_, size_t(at_), in_.size() / 2}); done > rate_ / 5) {
                in_.erase(in_.begin(), in_.begin() + std::ptrdiff_t(done * 2));
                next_ -= done;
                at_ -= double(done);
            }
        }
    }

    void clear() {
        in_.clear();
        tail_.clear();
        joined_ = false;
        next_ = 0;
        at_ = 0;
    }

private:
    // How far after `from` the sound looks most like the tail: every 4th place on every 4th sample, then around it.
    size_t best(size_t from) const {
        size_t found = 0;
        double top = -1e30;
        auto look = [&](size_t offset, size_t step) {
            const int16_t* piece = &in_[(from + offset) * 2];
            double match = 0, energy = 1;
            for (size_t i = 0; i < overlap_; i += step) {
                const double a = double(tail_[i * 2]) + tail_[i * 2 + 1], b = double(piece[i * 2]) + piece[i * 2 + 1];
                match += a * b;
                energy += b * b;
            }
            match /= std::sqrt(energy);
            if (match > top) {
                top = match;
                found = offset;
            }
        };
        for (size_t offset = 0; offset < seek_; offset += 4) {
            look(offset, 4);
        }
        const size_t low = found > 3 ? found - 3 : 0, high = std::min(found + 4, seek_);
        top = -1e30;
        for (size_t offset = low; offset < high; ++offset) {
            look(offset, 2);
        }
        return found;
    }

    size_t rate_, overlap_, piece_, seek_; // in frames
    std::vector<int16_t> in_, tail_;
    bool joined_ = false;
    size_t next_ = 0;
    double at_ = 0; // where the next piece is due
};

// How fast to play a game's sound so that `target` seconds of it stay queued: its own speed over the last second or so,
// a little slower while the queue is short and faster while it is long. Exactly 1 for a game that keeps up.
class SoundPace {
public:
    explicit SoundPace(double target) : target_(target) {}

    // The game made `heard` seconds of sound in the last `passed` seconds, and `queued` seconds are still to play.
    double speed(double heard, double passed, double queued) {
        if (passed > 0.5) { // a pause or a load, not the game's speed
            passed = heard = 0;
        }
        const double fade = std::exp(-passed / 0.7);
        heard_ = heard_ * fade + heard;
        passed_ = passed_ * fade + passed;
        const double own = passed_ > 0.1 ? heard_ / passed_ : 1;
        if (steady_ ? own > 0.97 && queued > std::max(target_ * 0.4, target_ - 0.06) && queued < std::min(target_ * 2, target_ + 0.1)
                    : own > 0.985 && queued > target_ * 0.8 && queued < target_ * 1.5) {
            steady_ = true;
            return 1;
        }
        steady_ = false;
        const double lean = std::clamp((queued - target_) / target_, -1.0, 1.0) * (queued < target_ ? 0.3 : 0.12);
        return std::clamp(std::clamp(own, 0.4, 1.0) * (1 + lean), 0.35, 1.12);
    }

private:
    double target_, heard_ = 0, passed_ = 0;
    bool steady_ = false;
};

} // namespace play
