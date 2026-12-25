#include "prx/libSceAgcDriver/Graphics/include/VertexFormatUnpack.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SpirvInterface.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

using namespace SpirvInterface;

constexpr std::uint32_t PackedComponents = 4;
constexpr std::uint32_t WideBits = 10;
constexpr std::uint32_t NarrowBits = 2;

class Unpacker {
public:
    Unpacker(const Module& module, std::span<const PackedVertexInput> inputs) : module(module) {
        for (std::uint32_t i = 0; i < module.firstFunction; ++i) Note(module.instructions[i], inputs);
        output.bound = module.words[3];
        output.words.reserve(module.words.size() + 256u);
        output.Copy(module.words.subspan(0, HeaderWords));
    }

    std::vector<std::uint32_t> Run() {
        for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
            if (module.instructions[i].opcode != spv::OpVariable) output.Copy(module.instructions[i].words);
        }
        Define();
        for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
            const auto& [opcode, code] = module.instructions[i];
            if (opcode != spv::OpVariable) continue;
            if (variables.contains(code[2])) output.Emit(spv::OpVariable, {pointerType, code[2], static_cast<std::uint32_t>(spv::StorageClassInput)});
            else output.Copy(code);
        }
        for (std::uint32_t i = module.firstFunction; i < module.instructions.size(); ++i) Rewrite(module.instructions[i]);
        output.words[3] = output.bound;
        return std::move(output.words);
    }

private:
    struct Element {
        std::uint32_t variable;
        std::uint32_t component;
    };

    const Module& module;
    std::map<std::uint32_t, VkFormat> variables;
    std::unordered_map<std::uint32_t, Element> elements;
    std::unordered_map<std::uint32_t, std::uint32_t> integers;
    std::uint32_t unsignedType = 0;
    std::uint32_t signedType = 0;
    std::uint32_t floatType = 0;
    std::uint32_t pointerType = 0;
    Append output{{}, 0};

    void Note(const Instruction& instruction, std::span<const PackedVertexInput> inputs) {
        const auto& code = instruction.words;
        if (instruction.opcode == spv::OpTypeFloat && module.IsFloat(code[1])) floatType = code[1];
        if (instruction.opcode == spv::OpTypeInt && code[2] == 32u) (code[3] == 0u ? unsignedType : signedType) = code[1];
        if (instruction.opcode == spv::OpConstant && code.size() == 4 && code[1] == unsignedType) integers.try_emplace(code[3], code[2]);
        if (instruction.opcode != spv::OpVariable || code[3] != spv::StorageClassInput) return;
        const auto location = module.locations.find(code[2]);
        if (location == module.locations.end()) return;
        const auto input = std::ranges::find(inputs, location->second, &PackedVertexInput::location);
        if (input != inputs.end()) variables[code[2]] = input->format;
    }

    std::uint32_t Integer(std::uint32_t value) {
        auto& id = integers[value];
        if (id == 0u) {
            id = output.Id();
            output.Emit(spv::OpConstant, {unsignedType, id, value});
        }
        return id;
    }

    void Define() {
        const auto type = [&](std::uint32_t& id, std::uint32_t isSigned) {
            if (id != 0u) return;
            id = output.Id();
            output.Emit(spv::OpTypeInt, {id, 32u, isSigned});
        };
        type(unsignedType, 0u);
        type(signedType, 1u);
        for (std::uint32_t component = 0; component < PackedComponents; ++component) static_cast<void>(Integer(component * WideBits));
        static_cast<void>(Integer(NarrowBits));
        pointerType = output.Id();
        output.Emit(spv::OpTypePointer, {pointerType, static_cast<std::uint32_t>(spv::StorageClassInput), unsignedType});
    }

    void Rewrite(const Instruction& instruction) {
        const auto& [opcode, code] = instruction;
        if ((opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) && code.size() == 5 && variables.contains(code[3])) {
            const auto component = module.Constant(code[4]);
            Require(component && *component < PackedComponents);
            elements[code[2]] = {code[3], *component};
        } else if (opcode == spv::OpLoad && variables.contains(code[3])) {
            Load(code, {code[3], 0u});
        } else if (opcode == spv::OpLoad && elements.contains(code[3])) {
            Load(code, elements[code[3]]);
        } else {
            Require(!Mentions(instruction, [&](std::uint32_t id) { return variables.contains(id) || elements.contains(id); }));
            output.Copy(code);
        }
    }

    void Load(std::span<const std::uint32_t> code, const Element& element) {
        const auto format = variables.at(element.variable);
        const auto raw = output.Id();
        output.Emit(spv::OpLoad, {unsignedType, raw, element.variable});
        const auto vector = module.Definition(code[1], spv::OpTypeVector, 4);
        if (vector.empty()) {
            Component(format, raw, element.component, code[1], code[2]);
            return;
        }
        Require(vector[3] <= PackedComponents);
        std::array<std::uint32_t, PackedComponents> parts{};
        for (std::uint32_t component = 0; component < vector[3]; ++component) {
            parts[component] = output.Id();
            Component(format, raw, component, vector[2], parts[component]);
        }
        output.Emit(spv::OpCompositeConstruct, {code[1], code[2]}, std::span<const std::uint32_t>(parts).first(vector[3]));
    }

    void Component(VkFormat format, std::uint32_t raw, std::uint32_t component, std::uint32_t type, std::uint32_t result) {
        const bool isSigned = format == VK_FORMAT_A2B10G10R10_SINT_PACK32 || format == VK_FORMAT_A2B10G10R10_SSCALED_PACK32;
        const bool scaled = format == VK_FORMAT_A2B10G10R10_USCALED_PACK32 || format == VK_FORMAT_A2B10G10R10_SSCALED_PACK32;
        const auto integer = isSigned ? signedType : unsignedType;
        Require(type == (scaled ? floatType : integer));
        auto source = raw;
        if (isSigned) {
            source = output.Id();
            output.Emit(spv::OpBitcast, {signedType, source, raw});
        }
        const auto value = scaled ? output.Id() : result;
        output.Emit(isSigned ? spv::OpBitFieldSExtract : spv::OpBitFieldUExtract, {integer, value, source, Integer(component * WideBits), Integer(component + 1u == PackedComponents ? NarrowBits : WideBits)});
        if (scaled) output.Emit(isSigned ? spv::OpConvertSToF : spv::OpConvertUToF, {floatType, result, value});
    }

    static void Require(bool condition) {
        if (!condition) throw std::runtime_error("AGC graphics: a vertex shader reads a packed vertex input in a form that cannot be unpacked");
    }
};

}

std::vector<std::uint32_t> UnpackVertexInputs(std::span<const std::uint32_t> vertex, std::span<const PackedVertexInput> inputs) {
    for (const auto& input : inputs) {
        if (!PackedVertexFormat(input.format)) throw std::runtime_error("AGC graphics: vertex format " + std::to_string(input.format) + " cannot be unpacked");
    }
    const Module module(vertex);
    return Unpacker(module, inputs).Run();
}

}
