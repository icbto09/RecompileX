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
        rayTraceEnabled_ = Getter(RayTrace, "get_Enabled", 1);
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
            Write(line, object.type == outputType_ ? outputQuality_ : rayTraceEnabled_, object.address);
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
        line.Write();
    }

    template <class Until>
    bool Smaller(const Objects<Host>& objects, float factor, const Until& until) {
        changes_ = 0;
        if (!AddOutputs(objects, factor)) return Refuse("smaller render outputs");
        return Keep("smaller render outputs", until);
    }

    template <class Until>
    bool NoRayTracing(const Objects<Host>& objects, const Until& until) {
        changes_ = 0;
        if (!AddRayTracing(objects)) return Refuse("no ray tracing");
        return Keep("no ray tracing", until);
    }

    template <class Until>
    bool Together(const Objects<Host>& objects, float factor, const Until& until) {
        changes_ = 0;
        const bool smaller = AddOutputs(objects, factor);
        const bool rayTracing = AddRayTracing(objects);
        if (!smaller && !rayTracing) return Refuse("both together");
        return Keep("both together", until);
    }

private:
    using Out = typename Host::Out;
    static constexpr uint32_t MostChanges = 64;
    static constexpr uint32_t RootBytes = 0x400;
    static constexpr int Interval = 200;

    struct Change {
        Path path;
        uint64_t object;
        uint64_t mark;
        uint32_t before;
        uint32_t wanted;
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
    Path rayTraceEnabled_;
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

    bool Read(const Path& path, uint32_t& value, uint64_t object = 0) const {
        const uint64_t address = Resolve<Host>(image_, path, object);
        value = 0;
        return address != 0 && path.bytes <= sizeof(value) && Host::Read(address, &value, path.bytes);
    }

    uint64_t PlaceOf(const Change& change) const {
        uint64_t mark = 0;
        if (!Host::Read(change.object, &mark, sizeof(mark)) || mark != change.mark) return 0;
        return Resolve<Host>(image_, change.path, change.object);
    }

    void Write(Out& line, const Path& path, uint64_t object = 0) const {
        uint32_t value = 0;
        if (Read(path, value, object)) line.Hex(value);
        else line.Text(" unknown");
    }

    bool Add(const Path& path, uint64_t object, uint32_t before, uint32_t wanted) {
        uint64_t mark = 0;
        if (changes_ == MostChanges || !Host::Read(object, &mark, sizeof(mark))) return false;
        changes[changes_++] = Change{path, object, mark, before, wanted, 0};
        return true;
    }

    bool AddOutputs(const Objects<Host>& objects, float factor) {
        bool any = false;
        for (uint32_t index = 0; index < objects.Count(); ++index) {
            uint32_t value = 0;
            if (objects.At(index).type != outputType_ || !objects.Still(objects.At(index)) || !Read(outputQuality_, value, objects.At(index).address)) continue;
            const auto before = __builtin_bit_cast(float, value);
            if (!(before >= 0.25f && before <= 2.0f)) continue;
            any = Add(outputQuality_, objects.At(index).address, value, __builtin_bit_cast(uint32_t, before * factor)) || any;
        }
        return any;
    }

    bool AddRayTracing(const Objects<Host>& objects) {
        bool any = false;
        for (uint32_t index = 0; index < objects.Count(); ++index) {
            uint32_t value = 0;
            if (objects.At(index).type != rayTraceType_ || !objects.Still(objects.At(index)) || !Read(rayTraceEnabled_, value, objects.At(index).address) || value != 1) continue;
            any = Add(rayTraceEnabled_, objects.At(index).address, value, 0) || any;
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
                const uint64_t address = PlaceOf(changes[index]);
                if (address == 0 || !Host::Read(address, &now, changes[index].path.bytes)) continue;
                if (now == changes[index].wanted) continue;
                stored = Host::Store(address, &changes[index].wanted, changes[index].path.bytes);
                ++changes[index].corrections;
            }
            if (!Host::Wait(Interval)) break;
        }
        line.Text("trial ends: ").Text(what).Text(stored ? "" : ", memory not writable").Text(", stored");
        for (uint32_t index = 0; index < changes_; ++index) {
            const uint64_t address = PlaceOf(changes[index]);
            if (address != 0) Host::Store(address, &changes[index].before, changes[index].path.bytes);
            line.Decimal(changes[index].corrections);
        }
        line.Text(" times").Write();
        return stored;
    }
};

}
