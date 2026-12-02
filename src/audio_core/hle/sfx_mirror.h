// ff-bgm1x: 효과음 음성 미러. 배속·느린 속도에서 게임 DSP 음성의 소리를 실제 시간 기준(1배속)으로 다시 낸다.
//
// 음성 하나가 소리 하나를 시작하면(켜짐, 리셋, 새 임베디드 버퍼) 그때의 속도에 따라 두 방식 중 하나로 낸다.
// 어느 쪽이든 원본 믹스에서는 그 소리를 뺀다. 사운드 라이브러리(시퀀스, 뱅크)는 해석하지 않는다.
//
// - 녹음 (배속 중): 음성이 오디오 프레임(160 샘플)마다 만드는 실제 출력(해독·음높이·필터 적용 후)에
//   게임이 준 볼륨(믹스별 gain × 믹서 볼륨)을 곱해 게임 시간 그대로 쌓고, 출력 쪽에서 원래 샘플레이트로 재생한다.
//   게임이 소리를 1배속보다 빨리 만들어 쌓이므로, 아직 게임이 내고 있는 소리가 일정 시간 넘게 밀리면
//   앞부분을 건너뛰어 따라잡는다 (짧은 효과음은 이 한도 안이라 끝까지 1배속으로 난다).
// - 앞당겨 해독 (느린 속도): 게임이 소리를 실제 시간보다 느리게 만들어 녹음으로는 끊기므로, 음성이 버퍼를
//   받는 순간 해독된 버퍼 전체를 받아 두고 음성의 재생 배율(음높이)대로 실제 시간에 낸다. 볼륨·음높이는
//   게임이 바꾼 때부터 따른다. 반복 버퍼는 게임이 음성을 끌 때까지 반복한다.
//
// DSP 효과: 게임이 믹스 1·2 에 건 메아리(delay) 효과를 1배속 쪽에서도 같은 계수로 입힌다. 그래서 믹스 0·1·2 를
// 따로 쌓고, 원래 샘플레이트에서 160 샘플씩 만들어 메아리를 입힌 뒤 합쳐, 오디오 장치 샘플레이트로 바꿔 낸다.
// 1배속 BGM(BgmReplacer)도 같은 블록에 믹스별로 더해 같은 메아리를 거친다.
// (울림(reverb) 효과는 에뮬레이터에 아직 구현이 없어 그대로 둔다)
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "audio_core/audio_types.h"
#include "audio_core/interpolate.h"
#include "common/common_types.h"

namespace AudioCore::HLE {

class SfxMirror {
public:
    static constexpr std::size_t kSources = 24;
    static constexpr std::size_t kMixes = 3;
    enum class Mode { Record, Ahead };

    // 원래 샘플레이트 160 샘플 한 블록, 믹스 0·1·2 별 (L, R)
    using MixBlock = std::array<std::array<std::array<float, 2>, samples_per_frame>, kMixes>;
    // 1배속 BGM 을 블록에 더하는 함수 (Mix 를 부른 쪽의 잠금 안에서 불린다)
    using BlockSource = std::function<void(MixBlock&)>;

    // ---- 에뮬레이션(DSP) 스레드 ----
    // 음성 source 가 새 소리를 시작했다 (앞의 소리는 쌓인 만큼 끝까지 낸다)
    void Begin(std::size_t source, Mode mode);
    // 음성 source 의 소리가 끝났다 (게임이 음성을 껐다)
    void End(std::size_t source);
    bool Active(std::size_t source) const;
    // 녹음: 이번 프레임 출력. gain: 믹스 3개 × 4채널(앞 L,R, 뒤 L,R), mixer_volume: 믹스별 볼륨.
    // 이 음성이 녹음 중이 아니면(Clear 등) false
    bool Feed(std::size_t source, const StereoFrame16& frame, const std::array<std::array<float, 4>, 3>& gain,
              const std::array<float, 3>& mixer_volume);
    // 앞당겨 해독: 음성이 받은 버퍼의 해독 결과 (loop: 반복 버퍼)
    void AheadBuffer(std::size_t source, const AudioInterp::StereoBuffer16& pcm, bool loop);
    // 앞당겨 해독: 지금 게임이 준 볼륨과 재생 배율. 이 음성이 미러 중이 아니면 false
    bool AheadUpdate(std::size_t source, const std::array<std::array<float, 4>, 3>& gain,
                     const std::array<float, 3>& mixer_volume, float rate);
    // 믹스 (index+1) 의 메아리 효과 (에뮬레이터 DelayEffect 가 지금 쓰는 값: 길이는 샘플, 계수는 실수)
    void SetDelay(std::size_t index, bool enable, u32 samples, float g, float a, float b);

    // ---- 오디오 출력 스레드 ----
    // 쌓인 효과음(sfx_volume 적용)과 bgm 이 더하는 1배속 BGM 을 메아리를 입혀 buffer 에 더한다.
    // bgm 은 낼 BGM 이 없으면 비워 둔다
    void Mix(s16* buffer, std::size_t frames, u32 sample_rate, float sfx_volume, const BlockSource& bgm);

    // 어느 스레드에서든
    void Clear();  // 모든 소리를 바로 멈춘다 (메아리 계수는 남긴다)

private:
    // 믹스별 스테레오 이득 (믹스 볼륨 포함)
    using MixGains = std::array<std::array<float, 2>, kMixes>;

    struct Event {
        Mode mode = Mode::Record;
        // 녹음: 샘플마다 믹스 0·1·2 의 (L, R) 6 개, 볼륨 적용, 원래 샘플레이트. 앞당김: (L, R) 2 개, 해독 그대로
        std::vector<float> data;
        double pos = 0;           // 재생 위치 (샘플 단위, data 앞에서 지운 만큼 빼 둔다)
        bool open = true;         // 게임이 아직 이 소리를 내고 있다
        // 앞당겨 해독
        MixGains gains{};      // 지금 볼륨
        float rate = 1.0f;     // 재생 배율 (원래 샘플레이트 대비)
        bool loop = false;     // 마지막 버퍼가 반복 버퍼
        std::size_t loop_start = 0;  // 그 버퍼의 시작 (샘플)
    };

    // 에뮬레이터의 DelayEffect 와 같은 식: y[n] = b y[n-1] + a v[n-N], v[n] = x[n] - g y[n].
    // 채널마다 독립인 선형 필터라 앞·뒤를 스테레오로 접은 뒤에 입혀도 결과가 같다
    struct Delay {
        bool enabled = false;
        u32 samples = 0;
        float g = 0, a = 0, b = 0;
        std::array<std::vector<float>, 2> v{};
        std::array<float, 2> last{};
        std::size_t pos = 0;
        void Reset();
        void Process(std::array<std::array<float, 2>, samples_per_frame>& frame);
    };

    void EndLocked(std::size_t source);
    // 원래 샘플레이트로 160 샘플을 만들어 out 에 붙인다
    void RenderBlockLocked(float sfx_volume, const BlockSource& bgm);

    mutable std::mutex mutex;
    std::array<std::shared_ptr<Event>, kSources> current{};  // 음성마다 지금 쌓고 있는 소리 (mutex)
    std::vector<std::shared_ptr<Event>> events;  // 재생할 소리 (mutex)
    std::array<Delay, 2> delay{};                // 믹스 1·2 의 메아리 (mutex)
    std::vector<float> out;   // 원래 샘플레이트로 만든 최종 소리 (L, R 번갈아, mutex)
    double out_pos = 0;       // out 안의 재생 위치 (샘플)
};

} // namespace AudioCore::HLE
