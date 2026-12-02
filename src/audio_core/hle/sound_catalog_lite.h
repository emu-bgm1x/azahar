// ff-audio1x: 소리 분류가 없는 기본판에서 SoundCatalog 대신 쓰는 최소 구현 (CMake 옵션 FFBGM_SOUND_LAB 이 꺼졌을 때).
// 사용자 분류·볼륨·나온 소리 목록·분류 파일은 없다. 분류 상수와 볼륨 배율 식만 1배속 코드와 함께 쓴다.
// Active() 가 항상 false 라 BgmReplacer 는 늘 자동 판단을 쓴다.
#pragma once

#include <cmath>
#include <string>
#include <fmt/format.h>
#include "common/common_types.h"

namespace AudioCore::HLE {

class SoundCatalog {
public:
    enum Kind {
        Kind_Unknown = -2,
        Kind_Auto = -1,
        Kind_None = 0,
        Kind_Bgm = 1,
        Kind_Jingle = 2,
        Kind_Cutscene = 3,
        Kind_Sfx = 4,
    };
    enum Type {
        Type_Stream = 0,
        Type_Wave = 1,
    };
    // 사람이 듣는 크기에 맞춘 배율 (SoundCatalog 와 같은 식, 효과음 볼륨에도 쓴다)
    static float PerceivedGain(float percent) {
        return percent <= 0.0f ? 0.0f : std::pow(percent / 100.0f, 1.661f);
    }
    static std::string EscapeName(const std::string& name) {
        std::string out;
        for (char c : name) {
            if (c == ' ') {
                out += "%20";
            } else if (c == '#') {
                out += "%23";
            } else if (c == '%') {
                out += "%25";
            } else if (static_cast<unsigned char>(c) < 0x20) {
                out += fmt::format("%{:02X}", static_cast<unsigned char>(c));
            } else {
                out.push_back(c);
            }
        }
        return out;
    }
    void SetGame(u64, const std::string&) {}
    bool Active() const {
        return false;
    }
    u32 UserVersion() const {
        return 0;
    }
    bool HasWaveEntries() const {
        return false;
    }
    int NoteSeen(const std::string&, int, const std::string&, int auto_kind, int*) {
        return auto_kind;
    }
    void Lookup(const std::string&, int*, int*) const {}
    bool Collecting() const {
        return false;
    }
};

} // namespace AudioCore::HLE
