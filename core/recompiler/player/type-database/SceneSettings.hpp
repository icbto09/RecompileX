#pragma once

#include "TypeDatabase.hpp"

namespace type_database {

template <class Host>
class SceneSettings {
public:
    static constexpr uint32_t Steps = 5;

    SceneSettings(const Image& image, const Reader<Host>& reader) : image_(image), reader_(reader) {
        constexpr const char* Renderer = "via.render.Renderer";
        constexpr const char* Config = "via.render.RenderConfig";
        constexpr const char* Upscaler = "via.render.UpscalingInterface";
        constexpr const char* Effects[] = {"get_MotionBlurEnable", "get_DepthOfFiledEnable", "get_GodRayEnable", "get_BloomEnable", "get_LensFlareEnable", "get_ChromaticAberration", "get_FilmGrainEnable"};
        quality_ = Getter(Upscaler, "get_UpscalingQuality", 4);
        enabled_ = Getter(Upscaler, "get_EnableUpscaling", 1);
        const Path config = Getter(Renderer, "get_RenderConfig", 8);
        effects_[0].path = Getter(Renderer, "get_DynamicShadowEnable", 1);
        effectCount_ = effects_[0].path.known ? 1 : 0;
        for (const char* effect : Effects) {
            Path path = config;
            if (path.Append(Getter(Config, effect, 1))) effects_[effectCount_++].path = path;
        }
    }

    bool Known() const { return quality_.known && enabled_.known; }

    static float Scale(const char* text) {
        constexpr float Parts = 120.0f;
        constexpr float Least = 0.2f;
        float value = 0;
        float place = 0;
        if (text == nullptr || *text == 0) return 0;
        for (; *text != 0; ++text) {
            if (*text == '.' && place == 0) place = 1;
            else if (*text < '0' || *text > '9') return 0;
            else if (place == 0) value = value * 10 + static_cast<float>(*text - '0');
            else value += static_cast<float>(*text - '0') * (place /= 10);
        }
        if (value < Least || value > 1) return 0;
        return static_cast<float>(static_cast<int>(value * Parts + 0.5f)) / Parts;
    }

    void Show() const {
        Out line;
        line.Text("upscaler enabled");
        Write(line, enabled_);
        line.Text(" quality");
        Write(line, quality_);
        line.Text(" effects");
        for (uint32_t index = 0; index < effectCount_; ++index) Write(line, effects_[index].path);
        line.Write();
    }

    bool Apply(float scale, bool effects) {
        const bool sized = ApplyScale(scale);
        ApplyEffects(effects);
        return sized;
    }

private:
    using Out = typename Host::Out;
    static constexpr uint32_t MostEffects = 8;
    static constexpr uint32_t QualityField = 0x10;
    static constexpr uint32_t ScalerField = 0x38;
    static constexpr uint32_t ScaleFunction = 0x120;

    struct Effect {
        Path path;
        bool turnedOff = false;
    };

    Image image_;
    const Reader<Host>& reader_;
    Path quality_;
    Path enabled_;
    Effect effects_[MostEffects];
    uint32_t effectCount_ = 0;
    uint64_t scales_ = 0;
    uint32_t own_[Steps] = {};

    Path Getter(const char* type, const char* method, uint32_t bytes) const {
        const uint64_t code = reader_.CodeNamed(type, method);
        const Path path = code == 0 ? Path{} : DecodeGetter(image_, code);
        if (path.known && path.bytes == bytes) return path;
        Out line;
        line.Text("getter not understood: ").Text(type).Text("::").Text(method).Text(" code").Hex(code).Write();
        return {};
    }

    bool FindScales() {
        uint64_t object = 0;
        uint64_t table = 0;
        if (scales_ != 0) return true;
        const uint64_t quality = Resolve<Host>(image_, quality_);
        if (quality < 0x10000 || !Host::Read(quality - QualityField + ScalerField, &object, sizeof(object)) || object < 0x10000 || !Host::Read(object, &table, sizeof(table))) return false;
        table = image_.Offset(table);
        if (!image_.Holds(table, ScaleFunction + 8)) return false;
        const uint64_t scales = ScaleTable(image_.Offset(Load<uint64_t>(image_.At(table + ScaleFunction))));
        if (scales == 0) return false;
        for (uint32_t index = 0; index < Steps; ++index) {
            own_[index] = Load<uint32_t>(image_.At(scales + index * 4));
            const auto scale = __builtin_bit_cast(float, own_[index]);
            if (!(scale > 0 && scale <= 1)) return false;
        }
        scales_ = scales;
        return true;
    }

    uint64_t ScaleTable(uint64_t function) const {
        constexpr uint32_t Size = 64;
        if (!reader_.IsFunction(function) || !image_.Holds(function, Size + 16)) return 0;
        for (uint32_t at = 0; at < Size; ++at) {
            const uint8_t* const code = image_.At(function + at);
            if (code[0] != 0x48 || code[1] != 0x8d || code[2] != 0x0d || code[7] != 0xc5 || code[8] != 0xfa || code[9] != 0x10 || code[11] != 0x81) continue;
            const uint64_t table = function + at + 7 + static_cast<uint64_t>(int64_t{Load<int32_t>(code + 3)});
            return image_.Holds(table, Steps * 4) ? table : 0;
        }
        return 0;
    }

    bool ApplyScale(float scale) {
        uint32_t step = 0;
        uint32_t enabled = 0;
        if (!FindScales() || !Read(enabled_, enabled) || enabled == 0 || !Read(quality_, step) || step == 0 || step > Steps) return false;
        bool current = false;
        for (uint32_t index = 0; index < Steps; ++index) {
            const uint64_t address = reinterpret_cast<uint64_t>(image_.base) + scales_ + index * 4;
            const bool smaller = index + 1 == step && scale < __builtin_bit_cast(float, own_[index]);
            const uint32_t wanted = smaller ? __builtin_bit_cast(uint32_t, scale) : own_[index];
            uint32_t now = 0;
            if (!Host::Read(address, &now, sizeof(now)) || now == wanted) continue;
            const bool stored = Host::Store(address, &wanted, sizeof(wanted));
            Out line;
            line.Text(stored ? "picture scale of quality" : "picture scale not writable, quality").Decimal(index + 1).Text(" from").Hex(now).Text(" to").Hex(wanted).Write();
            if (!stored) return false;
            current = current || index + 1 == step;
        }
        if (current) ChooseAgain(step);
        return true;
    }

    void ChooseAgain(uint32_t step) const {
        constexpr int Moment = 20;
        constexpr int Moments = 100;
        const uint64_t address = Resolve<Host>(image_, quality_);
        const uint32_t other = step == 1 ? step + 1 : step - 1;
        if (address == 0 || !Host::Store(address, &other, sizeof(other))) return;
        uint32_t now = other;
        int waited = 0;
        while (waited < Moments && now == other && Host::Wait(Moment)) {
            ++waited;
            if (!Host::Read(address, &now, sizeof(now))) break;
        }
        if (now == other) Host::Store(address, &step, sizeof(step));
        Out line;
        line.Text("upscaler quality").Decimal(step).Text(" chosen again after ms").Decimal(static_cast<uint64_t>(waited * Moment)).Write();
    }

    void ApplyEffects(bool on) {
        constexpr uint8_t Values[] = {0, 1};
        uint32_t changed = 0;
        for (uint32_t index = 0; index < effectCount_; ++index) {
            Effect& effect = effects_[index];
            uint32_t value = 0;
            if (!Read(effect.path, value)) continue;
            if (on ? !effect.turnedOff : value != 1) continue;
            effect.turnedOff = !on;
            if (value == Values[on]) continue;
            Host::Store(Resolve<Host>(image_, effect.path), &Values[on], 1);
            ++changed;
        }
        if (changed == 0) return;
        Out line;
        line.Text(on ? "effects turned on" : "effects turned off").Decimal(changed).Write();
    }

    bool Read(const Path& path, uint32_t& value) const {
        const uint64_t address = Resolve<Host>(image_, path);
        value = 0;
        return address != 0 && path.bytes <= sizeof(value) && Host::Read(address, &value, path.bytes);
    }

    void Write(Out& line, const Path& path) const {
        uint32_t value = 0;
        if (Read(path, value)) line.Hex(value);
        else line.Text(" unknown");
    }
};

}
