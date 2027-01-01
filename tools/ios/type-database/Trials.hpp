#pragma once

#include "TypeDatabase.hpp"

namespace type_database {

template <class Host>
class Trials {
public:
    Trials(const Image& image, const Reader<Host>& reader) : image_(image) {
        constexpr const char* Renderer = "via.render.Renderer";
        constexpr const char* Config = "via.render.RenderConfig";
        constexpr const char* Upscaler = "via.render.UpscalingInterface";
        constexpr const char* RayTracing[RayTracingCount] = {"get_RayTracingGIEnable", "get_RayTracingReflectionEnable", "get_RayTracingShadowEnable", "get_RayTracingTransparentEnable"};
        rate_ = Getter(reader, Renderer, "get_ImageQualityRate", 4);
        quality_ = Getter(reader, Upscaler, "get_UpscalingQuality", 4);
        qualities_ = Getter(reader, Upscaler, "get_UpscalingQualityCount", 4);
        enabled_ = Getter(reader, Upscaler, "get_EnableUpscaling", 1);
        algorithm_ = Getter(reader, Upscaler, "getUpscalingAlgorithm", 4);
        const Path config = Getter(reader, Renderer, "get_RenderConfig", 8);
        for (uint32_t index = 0; index < RayTracingCount; ++index) {
            rayTracing_[index] = config;
            if (!rayTracing_[index].Append(Getter(reader, Config, RayTracing[index], 1))) rayTracing_[index] = {};
        }
    }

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
        line.Text(" of");
        Write(line, qualities_);
        line.Text(" ray tracing");
        for (const Path& path : rayTracing_) Write(line, path);
        line.Write();
        ShowQualities();
    }

    template <class Until>
    bool Scale(const Until& until) {
        changes_ = 0;
        if (!AddScale()) return Refuse("a render scale of two thirds");
        return Keep("a render scale of two thirds", until);
    }

    template <class Until>
    bool Quality(const Until& until) {
        changes_ = 0;
        if (!AddQuality()) return Refuse("a lower upscaler quality");
        return Keep("a lower upscaler quality", until);
    }

    template <class Until>
    bool RayTracing(const Until& until) {
        changes_ = 0;
        if (!AddRayTracing()) return Refuse("no ray tracing");
        return Keep("no ray tracing", until);
    }

    template <class Until>
    bool Together(const Until& until) {
        changes_ = 0;
        bool smaller = AddQuality();
        if (!smaller) smaller = AddScale();
        const bool rayTracing = AddRayTracing();
        if (!smaller && !rayTracing) return Refuse("both together");
        return Keep("both together", until);
    }

private:
    using Out = typename Host::Out;
    static constexpr uint32_t RayTracingCount = 4;
    static constexpr uint32_t MostChanges = 8;
    static constexpr int Interval = 200;

    struct Change {
        Path path;
        uint32_t before;
        uint32_t wanted;
        uint32_t corrections;
    };

    Image image_;
    Path rate_;
    Path quality_;
    Path qualities_;
    Path enabled_;
    Path algorithm_;
    Path rayTracing_[RayTracingCount];
    Change changes[MostChanges];
    uint32_t changes_ = 0;

    Path Getter(const Reader<Host>& reader, const char* type, const char* method, uint32_t bytes) const {
        const uint64_t code = reader.CodeNamed(type, method);
        Path path = code == 0 ? Path{} : DecodeGetter(image_, code);
        Out line;
        line.Text("getter ").Text(type).Text("::").Text(method).Text(" code").Hex(code).Text(path.known ? path.ofObject ? " object" : " image" : " not understood");
        if (path.known && !path.ofObject) line.Hex(path.start);
        for (uint32_t index = 0; index < path.count; ++index) line.Hex(path.fields[index]);
        line.Text(" bytes").Decimal(path.bytes).Write();
        if (path.bytes != bytes) path = {};
        return path;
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

    void Add(const Path& path, uint32_t wanted) {
        uint32_t before = 0;
        if (changes_ < MostChanges && Read(path, before)) changes[changes_++] = Change{path, before, wanted, 0};
    }

    bool AddScale() {
        uint32_t value = 0;
        if (!Read(rate_, value)) return false;
        const auto before = __builtin_bit_cast(float, value);
        if (!(before >= 0.25f && before <= 2.0f)) return false;
        Add(rate_, __builtin_bit_cast(uint32_t, before * 2.0f / 3.0f));
        return true;
    }

    bool AddQuality() {
        uint32_t quality = 0;
        uint32_t count = 0;
        uint32_t enabled = 0;
        if (!Read(quality_, quality) || !Read(qualities_, count) || !Read(enabled_, enabled) || enabled != 1 || count > 16 || quality + 1 >= count) return false;
        Add(quality_, quality + 1);
        return true;
    }

    bool AddRayTracing() {
        bool any = false;
        for (const Path& path : rayTracing_) {
            uint32_t value = 0;
            if (!Read(path, value) || value != 1) continue;
            Add(path, 0);
            any = true;
        }
        return any;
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
                uint32_t now = 0;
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

    void ShowQualities() const {
        constexpr uint32_t Row = 64;
        constexpr uint32_t Rows = 6;
        constexpr uint32_t Table = 0x18;
        constexpr uint32_t Quality = 0x10;
        const uint64_t address = Resolve<Host>(image_, quality_);
        uint8_t bytes[Row];
        uint64_t table = 0;
        if (address < 0x10000 || !Host::Read(address - Quality, bytes, Row)) return;
        Out line;
        line.Text("upscaler ").Bytes(bytes, Row).Write();
        if (!Host::Read(address - Quality + Table, &table, sizeof(table)) || table < 0x10000) return;
        for (uint32_t row = 0; row < Rows && Host::Read(table + row * Row, bytes, Row); ++row) line.Text("qualities at").Hex(row * Row).Text(" ").Bytes(bytes, Row).Write();
    }
};

}
