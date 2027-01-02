#pragma once

#include "Objects.hpp"

namespace type_database {

template <class Host>
class Trials {
public:
    static constexpr const char* Output = "via.render.RenderOutput";
    static constexpr const char* RayTrace = "via.render.ExperimentalRayTrace";

    Trials(const Image& image, const Reader<Host>& reader) : image_(image), reader_(reader) {
        constexpr const char* Renderer = "via.render.Renderer";
        constexpr const char* Upscaler = "via.render.UpscalingInterface";
        constexpr const char* Manager = "via.SceneManager";
        rate_ = Getter(Renderer, "get_ImageQualityRate", 4);
        quality_ = Getter(Upscaler, "get_UpscalingQuality", 4);
        enabled_ = Getter(Upscaler, "get_EnableUpscaling", 1);
        algorithm_ = Getter(Upscaler, "getUpscalingAlgorithm", 4);
        scene_ = Getter(Manager, "get_MainScene", 8);
        view_ = Getter(Manager, "get_MainView", 8);
        outputQuality_ = Getter(Output, "get_ImageQuality", 4);
        rayTraceMode_ = Getter(RayTrace, "get_RaytracingMode", 4);
        constexpr const char* Config = "via.render.RenderConfig";
        constexpr const char* Effects[] = {"get_MotionBlurEnable", "get_DepthOfFiledEnable", "get_GodRayEnable", "get_BloomEnable", "get_LensFlareEnable", "get_ChromaticAberration", "get_FilmGrainEnable"};
        const Path config = Getter(Renderer, "get_RenderConfig", 8);
        effects_[effectCount_++] = Getter(Renderer, "get_DynamicShadowEnable", 1);
        for (const char* effect : Effects) {
            effects_[effectCount_] = config;
            if (effects_[effectCount_].Append(Getter(Config, effect, 1))) ++effectCount_;
        }
        enabledFlag_.known = true;
        enabledFlag_.ofObject = true;
        enabledFlag_.Add(EnabledField);
        enabledFlag_.bytes = 1;
        reader.WriteCode(reader.CodeNamed(RayTrace, "get_Enabled"), Short);
        outputType_ = reader.TypeNamed(Output);
        rayTraceType_ = reader.TypeNamed(RayTrace);
    }

    void Meet(Objects<Host>& objects) const {
        const Path* const roots[] = {&view_, &scene_};
        for (const Path* path : roots) {
            uint64_t object = 0;
            const uint64_t address = Resolve<Host>(image_, *path);
            if (address == 0 || !Host::Read(address, &object, sizeof(object)) || object < 0x10000) continue;
            objects.Object(object);
            objects.Root(object, RootBytes);
        }
        objects.Walk();
        for (uint32_t index = 0; index < objects.Count(); ++index) {
            const auto& object = objects.At(index);
            Out line;
            line.Text("met ");
            reader_.WriteType(line, object.type);
            line.Text(" at").Hex(object.address).Text(" held by").Hex(object.holder).Text(" value");
            Write(line, object.type == outputType_ ? outputQuality_ : enabledFlag_, object.address);
            if (object.type == rayTraceType_) {
                line.Text(" mode");
                Write(line, rayTraceMode_, object.address);
            }
            uint8_t bytes[192];
            if (Host::Read(object.address, bytes, sizeof(bytes))) line.Text(" ").Bytes(bytes, sizeof(bytes));
            line.Write();
        }
    }

    uint64_t Upscaler() const { return quality_.known && !quality_.ofObject ? quality_.start : 0; }
    uint32_t RateField() const { return rate_.known && rate_.count != 0 ? rate_.fields[rate_.count - 1] : 0; }

    void Show() const {
        Out line;
        line.Text("render scale");
        Write(line, rate_);
        line.Text(" upscaler enabled");
        Write(line, enabled_);
        line.Text(" algorithm");
        Write(line, algorithm_);
        line.Text(" quality");
        Write(line, quality_);
        line.Text(" effects");
        for (uint32_t index = 0; index < effectCount_; ++index) Write(line, effects_[index]);
        line.Write();
    }

    bool FindUpscaler() {
        constexpr uint32_t Functions = 48;
        constexpr uint32_t Most = 2048;
        uint64_t object = 0;
        uint64_t functions[Functions];
        const uint64_t table = ScalerTable(object);
        Out line;
        if (table == 0 || !image_.Holds(table, sizeof(functions))) return false;
        __builtin_memcpy(functions, image_.At(table), sizeof(functions));
        line.Text("upscaler object").Hex(object).Text(" table").Hex(table).Write();
        uint8_t bytes[96];
        if (Host::Read(object, bytes, sizeof(bytes))) line.Text("upscaler holds ").Bytes(bytes, sizeof(bytes)).Write();
        for (uint32_t index = 0; index < Functions; ++index) {
            const uint64_t code = image_.Offset(functions[index]);
            if (!reader_.IsFunction(code)) continue;
            line.Text("upscaler function").Hex(index * 8).Text(" code").Hex(code).Write();
            reader_.WriteCode(code, Most);
        }
        if (!FindScale()) return false;
        uint32_t step = 0;
        Read(quality_, step);
        line.Text("upscaler scales at").Hex(scales_).Text(" step").Decimal(step);
        for (uint32_t index = 0; index < Steps; ++index) line.Hex(Load<uint32_t>(image_.At(scales_ + index * 4)));
        line.Write();
        return true;
    }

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

    static long Seconds(const char* text, long otherwise) {
        constexpr long Most = 3600;
        if (text == nullptr || *text == 0) return otherwise;
        long value = 0;
        for (; *text != 0; ++text) {
            if (*text < '0' || *text > '9') return otherwise;
            value = value * 10 + (*text - '0');
            if (value > Most) return otherwise;
        }
        return value;
    }

    void Hold(float scale, bool fewerEffects) {
        constexpr int Moment = 1000;
        Out line;
        do {
            if (uint32_t before = 0; scale != 0 && FindScale() && Read(scale_, before) && __builtin_bit_cast(float, before) > scale) {
                const auto wanted = __builtin_bit_cast(uint32_t, scale);
                const bool stored = Host::Store(Resolve<Host>(image_, scale_), &wanted, sizeof(wanted));
                line.Text(stored ? "picture scale set, from" : "picture scale not writable, from").Hex(before).Text(" to").Hex(wanted).Write();
                if (!stored) return;
                ChooseAgain();
            }
            changes_ = 0;
            if (fewerEffects) AddEffects();
            for (uint32_t index = 0; index < changes_; ++index) Host::Store(Resolve<Host>(image_, changes[index].path), &changes[index].wanted, changes[index].path.bytes);
            if (changes_ != 0) line.Text("effects turned off").Decimal(changes_).Write();
        } while (Host::Wait(Moment));
    }

    template <class Until>
    bool Smaller(float scale, bool fewerEffects, const Until& until) {
        changes_ = 0;
        uint32_t before = 0;
        if (!Read(scale_, before)) return Refuse("a smaller picture");
        const auto now = __builtin_bit_cast(float, before);
        if (!(now > scale && now <= 1.0f)) return Refuse("a smaller picture");
        Add(scale_, before, __builtin_bit_cast(uint32_t, scale));
        if (fewerEffects) AddEffects();
        Host::Store(Resolve<Host>(image_, scale_), &changes[0].wanted, scale_.bytes);
        ChooseAgain();
        const bool kept = Keep(fewerEffects ? "a smaller picture with fewer effects" : "a smaller picture", until);
        ChooseAgain();
        return kept;
    }

    template <class Until>
    bool FewerEffects(const Until& until) {
        changes_ = 0;
        AddEffects();
        if (changes_ == 0) return Refuse("fewer effects");
        return Keep("fewer effects", until);
    }

private:
    using Out = typename Host::Out;
    static constexpr uint32_t MostChanges = 16;
    static constexpr uint32_t RootBytes = 0x400;
    static constexpr uint32_t Short = 128;
    static constexpr uint32_t EnabledField = 0x30;
    static constexpr uint32_t QualityField = 0x10;
    static constexpr uint32_t ScalerField = 0x38;
    static constexpr uint32_t ScaleFunction = 0x120;
    static constexpr uint32_t Steps = 5;
    static constexpr int Interval = 200;

    struct Change {
        Path path;
        uint64_t before;
        uint64_t wanted;
        uint32_t corrections;
    };

    Image image_;
    const Reader<Host>& reader_;
    Path rate_;
    Path quality_;
    Path enabled_;
    Path algorithm_;
    Path scene_;
    Path view_;
    Path outputQuality_;
    Path rayTraceMode_;
    Path effects_[MostChanges];
    uint32_t effectCount_ = 0;
    Path enabledFlag_;
    Path scale_;
    uint64_t scales_ = 0;
    uint32_t outputType_ = 0;
    uint32_t rayTraceType_ = 0;
    Change changes[MostChanges];
    uint32_t changes_ = 0;

    Path Getter(const char* type, const char* method, uint32_t bytes) const {
        const uint64_t code = reader_.CodeNamed(type, method);
        Path path = code == 0 ? Path{} : DecodeGetter(image_, code);
        Out line;
        line.Text("getter ").Text(type).Text("::").Text(method).Text(" code").Hex(code).Text(path.known ? path.ofObject ? " object" : " image" : " not understood");
        if (path.known && !path.ofObject) line.Hex(path.start);
        for (uint32_t index = 0; index < path.count; ++index) line.Hex(path.fields[index]);
        line.Text(" bytes").Decimal(path.bytes).Write();
        if (path.bytes != bytes) path = {};
        return path;
    }

    uint64_t ScalerTable(uint64_t& object) const {
        uint64_t table = 0;
        const uint64_t quality = Resolve<Host>(image_, quality_);
        if (quality < 0x10000 || !Host::Read(quality - QualityField + ScalerField, &object, sizeof(object)) || object < 0x10000 || !Host::Read(object, &table, sizeof(table))) return 0;
        table = image_.Offset(table);
        return image_.Holds(table, ScaleFunction + 8) ? table : 0;
    }

    bool FindScale() {
        uint64_t object = 0;
        uint32_t step = 0;
        if (scales_ == 0) {
            const uint64_t table = ScalerTable(object);
            if (table != 0) scales_ = ScaleTable(image_.Offset(Load<uint64_t>(image_.At(table + ScaleFunction))));
        }
        if (scales_ == 0 || !Read(quality_, step) || step == 0 || step > Steps) return false;
        scale_ = {};
        scale_.known = true;
        scale_.start = scales_ + (step - 1) * 4;
        scale_.bytes = 4;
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

    void AddEffects() {
        for (uint32_t index = 0; index < effectCount_; ++index) {
            uint32_t value = 0;
            if (Read(effects_[index], value) && value == 1) Add(effects_[index], value, 0);
        }
    }

    void ChooseAgain() const {
        constexpr int Moment = 2000;
        uint32_t step = 0;
        const uint64_t address = Resolve<Host>(image_, quality_);
        if (address == 0 || !Read(quality_, step) || step == 0) return;
        const uint32_t other = step == 1 ? step + 1 : step - 1;
        Host::Store(address, &other, sizeof(other));
        Host::Wait(Moment);
        uint32_t now = 0;
        Read(quality_, now);
        Host::Store(address, &step, sizeof(step));
        Out line;
        line.Text("upscaler quality").Decimal(step).Text(" chosen again, in between").Decimal(now).Write();
    }

    bool Read(const Path& path, uint32_t& value, uint64_t object = 0) const {
        const uint64_t address = Resolve<Host>(image_, path, object);
        value = 0;
        return address != 0 && path.bytes <= sizeof(value) && Host::Read(address, &value, path.bytes);
    }

    void Write(Out& line, const Path& path, uint64_t object = 0) const {
        uint32_t value = 0;
        if (Read(path, value, object)) line.Hex(value);
        else line.Text(" unknown");
    }

    void Add(const Path& path, uint64_t before, uint64_t wanted) {
        if (changes_ < MostChanges) changes[changes_++] = Change{path, before, wanted, 0};
    }

    static bool Refuse(const char* what) {
        Out line;
        line.Text("trial left out: ").Text(what).Write();
        return false;
    }

    template <class Until>
    bool Keep(const char* what, const Until& until) {
        Out line;
        line.Text("trial starts: ").Text(what);
        for (uint32_t index = 0; index < changes_; ++index) line.Text(", from").Hex(changes[index].before).Text(" to").Hex(changes[index].wanted);
        line.Write();
        bool stored = true;
        while (stored && !until()) {
            for (uint32_t index = 0; index < changes_ && stored; ++index) {
                uint64_t now = 0;
                const uint64_t address = Resolve<Host>(image_, changes[index].path);
                if (address == 0 || !Host::Read(address, &now, changes[index].path.bytes)) continue;
                if (now == changes[index].wanted) continue;
                stored = Host::Store(address, &changes[index].wanted, changes[index].path.bytes);
                ++changes[index].corrections;
            }
            if (!Host::Wait(Interval)) break;
        }
        line.Text("trial ends: ").Text(what).Text(stored ? "" : ", memory not writable").Text(", stored");
        for (uint32_t index = 0; index < changes_; ++index) {
            const uint64_t address = Resolve<Host>(image_, changes[index].path);
            if (address != 0) Host::Store(address, &changes[index].before, changes[index].path.bytes);
            line.Decimal(changes[index].corrections);
        }
        line.Text(" times").Write();
        return stored;
    }
};

}
