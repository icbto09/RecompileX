#pragma once

#include "TypeDatabase.hpp"

namespace type_database {

template <class Host>
class DetailSettings {
public:
    static constexpr const char* Rules = "StreamingTextureLoadLevelBias>2;TextureQuality=lowest;StreamingResidentTextureTargetSize*0.5;MeshQuality=lowest;StreamingMeshLoadLODBias>1;StreamingMeshMinimumLOD>1;ShadowQuality=lowest;DefaultShadowLodBias+1;TessellationFactorMultiplier*0.5;SmallObjectCullingEnable=1;SmallObjectCullingRatio*4;RayTracingGIEnable=0;RayTracingReflectionEnable=0;RayTracingShadowEnable=0;RayTracingTransparentEnable=0";

    DetailSettings(const Image& image, const Reader<Host>& reader, const char* changes) : image_(image), reader_(reader) {
        Parse(Rules);
        Parse(changes);
        const Path config = GetterOf("via.render.Renderer", "RenderConfig").path;
        uint32_t kept = 0;
        for (uint32_t index = 0; index < count_; ++index) {
            Setting setting = settings_[index];
            if (Locate(setting, config)) settings_[kept++] = setting;
        }
        count_ = kept;
    }

    bool Known() const { return count_ != 0; }

    void Show() const {
        Out line;
        for (uint32_t index = 0; index < count_; ++index) {
            const Setting& setting = settings_[index];
            uint32_t value = 0;
            line.Text("detail ").Text(setting.name);
            if (!Read(setting, value)) {
                line.Text(" unknown").Write();
                continue;
            }
            line.Hex(value).Text(setting.path.real ? " real, low" : ", low").Hex(Wanted(setting, value));
            if (setting.named) {
                line.Text(" of");
                reader_.WriteConstants(line, setting.type, setting.path.bytes);
            }
            line.Write();
        }
    }

    bool Apply(bool low) {
        bool all = true;
        for (uint32_t index = 0; index < count_; ++index) all = (low ? Lower(settings_[index]) : Restore(settings_[index])) && all;
        return all;
    }

private:
    using Out = typename Host::Out;
    static constexpr uint32_t Most = 32;
    static constexpr uint32_t Longest = 64;

    struct Setting {
        char name[Longest] = {};
        char word[Longest] = {};
        char how = 0;
        double number = 0;
        Path path;
        uint32_t type = 0;
        uint32_t constant = 0;
        uint32_t none = 0;
        uint32_t own = 0;
        uint32_t rewritten = 0;
        bool named = false;
        bool hasNone = false;
        bool changed = false;
    };

    struct Getter {
        Path path;
        uint32_t type = 0;
    };

    Image image_;
    const Reader<Host>& reader_;
    Setting settings_[Most];
    uint32_t count_ = 0;

    static bool Letter(char value) { return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_'; }
    static bool Digit(char value) { return value >= '0' && value <= '9'; }

    static bool Number(const char* text, double& number) {
        const bool negative = *text == '-';
        if (negative) ++text;
        if (!Digit(*text)) return false;
        double value = 0;
        double place = 0;
        for (; *text != 0; ++text) {
            if (*text == '.' && place == 0) place = 1;
            else if (!Digit(*text)) return false;
            else if (place == 0) value = value * 10 + (*text - '0');
            else value += (*text - '0') * (place /= 10);
        }
        number = negative ? -value : value;
        return value < 1e9;
    }

    static uint32_t Copy(char* to, const char* from, bool (*wanted)(char)) {
        uint32_t size = 0;
        while (size + 1 < Longest && wanted(from[size])) {
            to[size] = from[size];
            ++size;
        }
        to[size] = 0;
        return size;
    }

    void Parse(const char* text) {
        const auto inName = [](char value) { return Letter(value) || Digit(value) || value == '.'; };
        const auto inValue = [](char value) { return Letter(value) || Digit(value) || value == '.' || value == '-'; };
        while (text != nullptr && *text != 0) {
            if (*text == ';' || *text == ' ') {
                ++text;
                continue;
            }
            Setting setting;
            const char* at = text + Copy(setting.name, text, inName);
            setting.how = *at;
            if (setting.how != 0 && setting.how != ';') ++at;
            at += Copy(setting.word, at, inValue);
            while (*at == ' ') ++at;
            const bool ended = *at == 0 || *at == ';';
            const bool removes = setting.how == '-' && setting.word[0] == 0;
            const bool counts = Number(setting.word, setting.number);
            const bool names = setting.how == '=' && Letter(setting.word[0]);
            const bool known = setting.how == '=' || setting.how == '+' || setting.how == '*' || setting.how == '>';
            setting.named = names;
            if (!ended || setting.name[0] == 0 || !(removes || names || (known && counts)) || !Put(setting, removes)) {
                Out line;
                line.Text("detail rule not understood: ").Text(setting.name).Write();
            }
            text = at;
            while (*text != 0 && *text != ';') ++text;
        }
    }

    bool Put(const Setting& setting, bool removes) {
        uint32_t index = 0;
        while (index < count_ && !Same(settings_[index].name, setting.name)) ++index;
        if (removes) {
            if (index == count_) return true;
            for (--count_; index < count_; ++index) settings_[index] = settings_[index + 1];
            return true;
        }
        if (index == Most) return false;
        settings_[index] = setting;
        if (index == count_) ++count_;
        return true;
    }

    Getter GetterOf(const char* type, const char* name) const {
        char getter[Longest + 4] = {'g', 'e', 't', '_'};
        for (uint32_t index = 0; name[index] != 0 && index < Longest; ++index) getter[index + 4] = name[index];
        const uint32_t method = reader_.MethodNamed(type, getter);
        const uint64_t code = method == 0 ? 0 : reader_.CodeOf(method);
        if (code == 0) return {};
        return {DecodeGetter(image_, code), reader_.Returned(method)};
    }

    bool Locate(Setting& setting, const Path& config) const {
        constexpr const char* OfRenderer = "Renderer.";
        constexpr const char* OfConfig = "RenderConfig.";
        constexpr const char* Lowest[] = {"lowest", "verylow", "low"};
        const bool onlyRenderer = Starts(setting.name, OfRenderer);
        const bool onlyConfig = Starts(setting.name, OfConfig);
        const char* const name = setting.name + (onlyRenderer ? Length(OfRenderer) : onlyConfig ? Length(OfConfig) : 0);
        Out line;
        if (!onlyRenderer) {
            const Getter getter = GetterOf("via.render.RenderConfig", name);
            setting.path = config;
            if (!setting.path.Append(getter.path)) setting.path = {};
            setting.type = getter.type;
        }
        if (!setting.path.known && !onlyConfig) {
            const Getter getter = GetterOf("via.render.Renderer", name);
            setting.path = getter.path;
            setting.type = getter.type;
        }
        if (!setting.path.known || setting.path.ofObject || (setting.path.bytes != 1 && setting.path.bytes != 4)) {
            line.Text("detail ").Text(setting.name).Text(" not found").Write();
            return false;
        }
        if (!setting.named) return true;
        setting.hasNone = SameWord(setting.word, Lowest[0]) && reader_.ConstantNamed(setting.type, "none", setting.path.bytes, setting.none);
        if (reader_.ConstantNamed(setting.type, setting.word, setting.path.bytes, setting.constant)) return true;
        if (SameWord(setting.word, Lowest[0]))
            for (const char* word : Lowest)
                if (reader_.ConstantNamed(setting.type, word, setting.path.bytes, setting.constant)) return true;
        line.Text("detail ").Text(setting.name).Text(" has no ").Text(setting.word).Text(" among");
        reader_.WriteConstants(line, setting.type, setting.path.bytes);
        line.Write();
        return false;
    }

    static uint32_t Wanted(const Setting& setting, uint32_t own) {
        if (setting.named) return setting.hasNone && own == setting.none ? own : setting.constant;
        const bool byte = setting.path.bytes == 1;
        const double before = setting.path.real ? double{__builtin_bit_cast(float, own)} : byte ? static_cast<double>(own) : static_cast<double>(static_cast<int32_t>(own));
        double wanted = setting.number;
        if (setting.how == '+') wanted = before + setting.number;
        if (setting.how == '*') wanted = before * setting.number;
        if (setting.how == '>') wanted = before > setting.number ? before : setting.number;
        if (setting.path.real) return __builtin_bit_cast(uint32_t, static_cast<float>(wanted));
        if (setting.how == '*' && before <= 0) return own;
        const double least = byte ? 0.0 : -2147483648.0;
        const double most = byte ? 255.0 : 2147483647.0;
        return static_cast<uint32_t>(static_cast<int32_t>(wanted < least ? least : wanted > most ? most : wanted));
    }

    bool Read(const Setting& setting, uint32_t& value) const {
        const uint64_t address = Resolve<Host>(image_, setting.path);
        value = 0;
        return address != 0 && Host::Read(address, &value, setting.path.bytes);
    }

    bool Store(const Setting& setting, uint32_t value) const {
        const uint64_t address = Resolve<Host>(image_, setting.path);
        return address != 0 && Host::Store(address, &value, setting.path.bytes);
    }

    bool Lower(Setting& setting) {
        constexpr uint32_t MostTold = 3;
        uint32_t now = 0;
        if (!Read(setting, now)) return false;
        if (setting.changed && now == Wanted(setting, setting.own)) return true;
        const bool again = setting.changed;
        const uint32_t wanted = Wanted(setting, now);
        setting.own = now;
        setting.changed = wanted != now;
        if (again) ++setting.rewritten;
        if (!setting.changed) return true;
        const bool stored = Store(setting, wanted);
        setting.changed = stored;
        if (!again || setting.rewritten <= MostTold) {
            Out line;
            line.Text("detail ").Text(setting.name).Text(stored ? " from" : " not writable, from").Hex(now).Text(" to").Hex(wanted).Text(again ? " again" : "").Write();
        }
        return stored;
    }

    bool Restore(Setting& setting) {
        if (!setting.changed) return true;
        uint32_t now = 0;
        if (!Read(setting, now)) return false;
        const bool ours = now == Wanted(setting, setting.own);
        if (ours && !Store(setting, setting.own)) return false;
        Out line;
        line.Text("detail ").Text(setting.name).Text(" back to").Hex(ours ? setting.own : now).Text(", rewritten by the game").Decimal(setting.rewritten).Text(" times").Write();
        setting.changed = false;
        setting.rewritten = 0;
        return true;
    }
};

}
