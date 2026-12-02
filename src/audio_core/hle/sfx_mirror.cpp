// ff-bgm1x: 효과음 음성 미러. 설명은 sfx_mirror.h
#include "audio_core/hle/bgm_replacer.h"
#include "common/logging/log.h"
#include "audio_core/hle/sfx_mirror.h"

#include <algorithm>

namespace AudioCore::HLE {

namespace {
// 녹음: 아직 게임이 내고 있는 소리가 이만큼 넘게 밀리면 따라잡는다 (원래 샘플레이트 기준 2.5초)
constexpr double kMaxLag = native_sample_rate * 2.5;
// 재생이 이만큼 지나면 앞부분 데이터를 지운다
constexpr std::size_t kTrimSamples = native_sample_rate * 2;
// 메아리 길이 상한 (에뮬레이터의 DelayEffect 와 같은 4초)
constexpr u32 kMaxDelaySamples = 4 * native_sample_rate;
// 녹음 데이터: 샘플마다 믹스 3개 × (L, R)
constexpr std::size_t kRecordStride = SfxMirror::kMixes * 2;

void MixStereoGains(const std::array<std::array<float, 4>, 3>& gain, const std::array<float, 3>& mixer_volume,
                    std::array<std::array<float, 2>, SfxMirror::kMixes>& out) {
    // 믹서와 같은 방식으로 스테레오로 접는다: 왼쪽 = 앞 L + 뒤 L, 오른쪽 = 앞 R + 뒤 R (믹스별 볼륨을 곱함)
    for (std::size_t m = 0; m < SfxMirror::kMixes; ++m) {
        out[m][0] = mixer_volume[m] * (gain[m][0] + gain[m][2]);
        out[m][1] = mixer_volume[m] * (gain[m][1] + gain[m][3]);
    }
}
} // namespace

void SfxMirror::Delay::Reset() {
    enabled = false;
    samples = 0;
    g = a = b = 0;
    for (auto& c : v) c.clear();
    last.fill(0);
    pos = 0;
}

void SfxMirror::Delay::Process(std::array<std::array<float, 2>, samples_per_frame>& frame) {
    if (!enabled || samples == 0) return;
    for (std::size_t k = 0; k < samples_per_frame; ++k) {
        const std::size_t p = (pos + k) % samples;
        for (std::size_t c = 0; c < 2; ++c) {
            const float y = b * last[c] + a * v[c][p];  // y[n] = b y[n-1] + a v[n-N]
            v[c][p] = frame[k][c] - g * y;              // v[n] = x[n] - g y[n]
            last[c] = y;
            frame[k][c] = y;
        }
    }
    pos = (pos + samples_per_frame) % samples;
}

void SfxMirror::Begin(std::size_t source, Mode mode) {
    if (source >= kSources) return;
    auto e = std::make_shared<Event>();
    e->mode = mode;
    e->data.reserve(samples_per_frame * (mode == Mode::Record ? kRecordStride : 2) * 64);
    std::lock_guard lock(mutex);
    EndLocked(source);
    current[source] = e;
    events.push_back(std::move(e));
}

void SfxMirror::End(std::size_t source) {
    if (source >= kSources) return;
    std::lock_guard lock(mutex);
    EndLocked(source);
}

void SfxMirror::EndLocked(std::size_t source) {
    if (!current[source]) return;
    current[source]->open = false;
    current[source] = nullptr;
}

bool SfxMirror::Active(std::size_t source) const {
    if (source >= kSources) return false;
    std::lock_guard lock(mutex);
    return current[source] != nullptr;
}

bool SfxMirror::Feed(std::size_t source, const StereoFrame16& frame,
                     const std::array<std::array<float, 4>, 3>& gain, const std::array<float, 3>& mixer_volume) {
    if (source >= kSources) return false;
    MixGains g;
    MixStereoGains(gain, mixer_volume, g);
    std::lock_guard lock(mutex);
    if (!current[source]) return false;
    auto& data = current[source]->data;
    for (const auto& s : frame) {
        for (std::size_t m = 0; m < kMixes; ++m) {
            data.push_back(s[0] * g[m][0]);
            data.push_back(s[1] * g[m][1]);
        }
    }
    return true;
}

void SfxMirror::AheadBuffer(std::size_t source, const AudioInterp::StereoBuffer16& pcm, bool loop) {
    if (source >= kSources) return;
    std::lock_guard lock(mutex);
    Event* e = current[source].get();
    if (!e) return;
    e->loop = loop;
    e->loop_start = e->data.size() / 2;
    for (const auto& s : pcm) {
        e->data.push_back(s[0]);
        e->data.push_back(s[1]);
    }
}

bool SfxMirror::AheadUpdate(std::size_t source, const std::array<std::array<float, 4>, 3>& gain,
                            const std::array<float, 3>& mixer_volume, float rate) {
    if (source >= kSources) return false;
    MixGains g;
    MixStereoGains(gain, mixer_volume, g);
    std::lock_guard lock(mutex);
    Event* e = current[source].get();
    if (!e) return false;
    e->gains = g;
    e->rate = rate > 0 ? rate : 1.0f;
    return true;
}

void SfxMirror::SetDelay(std::size_t index, bool enable, u32 samples, float g, float a, float b) {
    if (index >= delay.size()) return;
    std::lock_guard lock(mutex);
    Delay& d = delay[index];
    if (!enable || samples == 0) {
        // 꺼짐 (0 샘플 메아리도 에뮬레이터처럼 끈다)
        if (d.enabled) d.Reset();
        return;
    }
    samples = std::min(samples, kMaxDelaySamples);
    d.g = g;
    d.a = a;
    d.b = b;
    d.enabled = true;
    if (samples != d.samples || d.v[0].empty()) {
        d.samples = samples;
        d.pos = 0;
        d.last.fill(0);
        for (auto& c : d.v) c.assign(samples, 0.0f);
    }
}

void SfxMirror::RenderBlockLocked(float sfx_volume, const BlockSource& bgm) {
    MixBlock acc{};
    for (auto it = events.begin(); it != events.end();) {
        Event& e = **it;
        const bool ahead = e.mode == Mode::Ahead;
        const std::size_t stride = ahead ? 2 : kRecordStride;
        const double step = ahead ? e.rate : 1.0;
        // 녹음: 게임이 아직 내는 소리가 많이 밀렸으면 따라잡는다
        if (!ahead && e.open) {
            const double n = static_cast<double>(e.data.size() / stride);
            if (n - e.pos > kMaxLag) {
                if (BgmReplacer::Diag()) LOG_INFO(Audio_DSP, "ff-diag catchup n={} pos={}", n, e.pos);
                e.pos = n - kMaxLag / 2;
            }
        }
        bool done = false;
        for (std::size_t k = 0; k < samples_per_frame; ++k) {
            std::size_t idx = static_cast<std::size_t>(e.pos);
            if ((idx + 2) * stride > e.data.size()) {
                if (ahead && e.loop && e.open && e.data.size() / 2 > e.loop_start + 1) {
                    // 반복 버퍼: 게임이 음성을 끌 때까지 그 버퍼를 되풀이한다
                    e.pos = static_cast<double>(e.loop_start) + (e.pos - idx);
                    idx = e.loop_start;
                } else {
                    // 쌓인 만큼 다 냈다: 게임이 아직 내는 중이면 다음 데이터를 기다리고, 끝났으면 지운다
                    done = !e.open;
                    break;
                }
            }
            const float frac = static_cast<float>(e.pos - idx);
            const float* s0 = &e.data[idx * stride];
            const float* s1 = s0 + stride;
            if (ahead) {
                const float l = (s0[0] + (s1[0] - s0[0]) * frac) * sfx_volume;
                const float r = (s0[1] + (s1[1] - s0[1]) * frac) * sfx_volume;
                for (std::size_t m = 0; m < kMixes; ++m) {
                    acc[m][k][0] += l * e.gains[m][0];
                    acc[m][k][1] += r * e.gains[m][1];
                }
            } else {
                for (std::size_t m = 0; m < kMixes; ++m) {
                    acc[m][k][0] += (s0[m * 2] + (s1[m * 2] - s0[m * 2]) * frac) * sfx_volume;
                    acc[m][k][1] += (s0[m * 2 + 1] + (s1[m * 2 + 1] - s0[m * 2 + 1]) * frac) * sfx_volume;
                }
            }
            e.pos += step;
        }
        if (done || (ahead && e.loop && !e.open)) {
            if (BgmReplacer::Diag()) {
                LOG_INFO(Audio_DSP, "ff-diag event-done mode={} samples={} loop={}", static_cast<int>(e.mode),
                         e.data.size() / stride, e.loop);
            }
            // 끝났거나, 게임이 끈 반복 소리
            it = events.erase(it);
            continue;
        }
        if (e.pos > kTrimSamples && !(ahead && e.loop)) {
            const std::size_t cut = static_cast<std::size_t>(e.pos) - 1;
            e.data.erase(e.data.begin(), e.data.begin() + static_cast<std::ptrdiff_t>(cut * stride));
            e.pos -= static_cast<double>(cut);
            if (e.loop_start >= cut) e.loop_start -= cut;
        }
        ++it;
    }
    // 1배속 BGM 도 믹스별로 더한다 (게임이 BGM 을 보낸 믹스의 메아리를 같이 거친다)
    if (bgm) bgm(acc);
    // 믹스 1·2 에 게임이 건 메아리를 입힌다 (에뮬레이터 믹서와 같은 순서: 효과 뒤 합침)
    delay[0].Process(acc[1]);
    delay[1].Process(acc[2]);
    for (std::size_t k = 0; k < samples_per_frame; ++k) {
        out.push_back(acc[0][k][0] + acc[1][k][0] + acc[2][k][0]);
        out.push_back(acc[0][k][1] + acc[1][k][1] + acc[2][k][1]);
    }
}

void SfxMirror::Mix(s16* buffer, std::size_t frames, u32 sample_rate, float sfx_volume, const BlockSource& bgm) {
    if (sample_rate == 0) return;
    std::lock_guard lock(mutex);
    // 낼 소리도, 울리고 있을 메아리도 없으면 아무것도 하지 않는다
    if (events.empty() && !bgm && !delay[0].enabled && !delay[1].enabled) {
        out.clear();
        out_pos = 0;
        return;
    }
    const double step = static_cast<double>(native_sample_rate) / sample_rate;
    const double need = out_pos + step * static_cast<double>(frames) + 2;
    while (static_cast<double>(out.size() / 2) < need) RenderBlockLocked(sfx_volume, bgm);
    for (std::size_t i = 0; i < frames; ++i) {
        const std::size_t idx = static_cast<std::size_t>(out_pos);
        const float frac = static_cast<float>(out_pos - idx);
        const float l = out[idx * 2] + (out[idx * 2 + 2] - out[idx * 2]) * frac;
        const float r = out[idx * 2 + 1] + (out[idx * 2 + 3] - out[idx * 2 + 1]) * frac;
        buffer[i * 2] = static_cast<s16>(std::clamp(buffer[i * 2] + l, -32768.0f, 32767.0f));
        buffer[i * 2 + 1] = static_cast<s16>(std::clamp(buffer[i * 2 + 1] + r, -32768.0f, 32767.0f));
        out_pos += step;
    }
    const std::size_t used = static_cast<std::size_t>(out_pos);
    out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(used * 2));
    out_pos -= static_cast<double>(used);
}

void SfxMirror::Clear() {
    std::lock_guard lock(mutex);
    for (auto& e : events) e->open = false;
    events.clear();
    for (auto& c : current) c = nullptr;
    // 메아리는 남은 울림만 지운다 (계수는 게임이 다시 바꿀 때까지 그대로)
    for (auto& d : delay) {
        for (auto& c : d.v) std::fill(c.begin(), c.end(), 0.0f);
        d.last.fill(0);
    }
    out.clear();
    out_pos = 0;
}

} // namespace AudioCore::HLE
