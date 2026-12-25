#include "prx/libSceAgcDriver/Graphics/include/MeshInterfaceTrim.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint32_t HeaderWords = 5;
constexpr std::uint32_t VectorComponents = 4;
constexpr std::uint32_t Corners = 3;
constexpr std::uint32_t AllComponents = (1u << VectorComponents) - 1u;

struct Instruction {
    std::uint32_t opcode;
    std::span<const std::uint32_t> words;
};

struct Module {
    std::span<const std::uint32_t> words;
    std::vector<Instruction> instructions;
    std::unordered_map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    std::unordered_map<std::uint32_t, std::uint32_t> locations;
    std::set<std::uint32_t> perPrimitive;
    std::set<std::uint32_t> perPrimitiveBlocks;
    std::uint32_t firstFunction = 0;

    explicit Module(std::span<const std::uint32_t> source) : words(source) {
        if (words.size() < HeaderWords || words[0] != spv::MagicNumber) throw std::runtime_error("mesh interface: not a SPIR-V module");
        bool functions = false;
        for (std::size_t cursor = HeaderWords; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            if (count == 0u || cursor + count > words.size()) throw std::runtime_error("mesh interface: malformed SPIR-V instruction");
            const Instruction instruction{words[cursor] & 0xffffu, words.subspan(cursor, count)};
            if (instruction.opcode == spv::OpFunction && !functions) {
                functions = true;
                firstFunction = static_cast<std::uint32_t>(instructions.size());
            }
            instructions.push_back(instruction);
            Note(instruction, functions);
            cursor += count;
        }
        if (!functions) throw std::runtime_error("mesh interface: the SPIR-V module has no function");
    }

    [[nodiscard]] std::span<const std::uint32_t> Definition(std::uint32_t id, std::uint32_t opcode, std::size_t count) const {
        const auto found = definitions.find(id);
        if (found == definitions.end() || (found->second[0] & 0xffffu) != opcode || found->second.size() != count) return {};
        return found->second;
    }

    [[nodiscard]] std::optional<std::uint32_t> Constant(std::uint32_t id) const {
        const auto constant = Definition(id, spv::OpConstant, 4);
        if (constant.empty() || Definition(constant[1], spv::OpTypeInt, 4).empty()) return std::nullopt;
        return constant[3];
    }

    [[nodiscard]] bool IsFloat(std::uint32_t id) const {
        const auto type = Definition(id, spv::OpTypeFloat, 3);
        return !type.empty() && type[2] == 32u;
    }

    [[nodiscard]] bool IsFloatVector(std::uint32_t id, std::uint32_t components) const {
        const auto type = Definition(id, spv::OpTypeVector, 4);
        return !type.empty() && type[3] == components && IsFloat(type[2]);
    }

    [[nodiscard]] bool IsCornerArray(std::uint32_t id) const {
        const auto type = Definition(id, spv::OpTypeArray, 4);
        return !type.empty() && Constant(type[3]) == Corners && IsFloatVector(type[2], VectorComponents);
    }

private:
    void Note(const Instruction& instruction, bool functions) {
        const auto& code = instruction.words;
        switch (instruction.opcode) {
            case spv::OpDecorate:
                if (code.size() == 4 && code[2] == spv::DecorationLocation) locations[code[1]] = code[3];
                if (code.size() == 3 && code[2] == spv::DecorationPerPrimitiveEXT) perPrimitive.insert(code[1]);
                break;
            case spv::OpMemberDecorate:
                if (code.size() == 4 && code[3] == spv::DecorationPerPrimitiveEXT) perPrimitiveBlocks.insert(code[1]);
                break;
            case spv::OpTypeInt:
            case spv::OpTypeFloat:
            case spv::OpTypeBool:
            case spv::OpTypeVector:
            case spv::OpTypeArray:
            case spv::OpTypeStruct:
            case spv::OpTypePointer:
                if (code.size() >= 2) definitions[code[1]] = code;
                break;
            case spv::OpConstant:
            case spv::OpVariable:
                if (!functions && code.size() >= 4) definitions[code[2]] = code;
                break;
            default:
                break;
        }
    }
};

struct Parameter {
    std::uint32_t variable = 0;
    std::uint32_t elementCount = 0;
    std::uint32_t components = 0;
};

using Parameters = std::map<std::uint32_t, Parameter>;

struct Append {
    std::vector<std::uint32_t> words;
    std::uint32_t bound;

    std::uint32_t Id() { return bound++; }

    void Emit(std::uint32_t opcode, std::initializer_list<std::uint32_t> operands, std::span<const std::uint32_t> more = {}) {
        words.push_back(static_cast<std::uint32_t>(operands.size() + more.size() + 1u) << 16u | opcode);
        words.insert(words.end(), operands);
        words.insert(words.end(), more.begin(), more.end());
    }

    void Copy(std::span<const std::uint32_t> code) { words.insert(words.end(), code.begin(), code.end()); }
};

std::span<const std::uint32_t> OperandIds(const Instruction& instruction) {
    const auto& code = instruction.words;
    const auto upTo = [&](std::size_t count) { return code.subspan(1, std::min(count, code.size()) - 1u); };
    switch (instruction.opcode) {
        case spv::OpLine:
        case spv::OpNoLine:
        case spv::OpFunction:
        case spv::OpFunctionParameter:
        case spv::OpFunctionEnd:
        case spv::OpLabel:
        case spv::OpBranch:
        case spv::OpSelectionMerge:
        case spv::OpLoopMerge:
        case spv::OpReturn:
        case spv::OpKill:
        case spv::OpUnreachable: return {};
        case spv::OpSwitch:
        case spv::OpBranchConditional: return upTo(2);
        case spv::OpVariable:
        case spv::OpStore: return upTo(3);
        case spv::OpLoad:
        case spv::OpCompositeExtract: return upTo(4);
        case spv::OpCompositeInsert:
        case spv::OpVectorShuffle: return upTo(5);
        case spv::OpImageWrite: return upTo(4);
        case spv::OpImageFetch:
        case spv::OpImageRead:
        case spv::OpImageSparseFetch:
        case spv::OpImageSparseRead:
        case spv::OpImageSampleImplicitLod:
        case spv::OpImageSampleExplicitLod:
        case spv::OpImageSampleProjImplicitLod:
        case spv::OpImageSampleProjExplicitLod:
        case spv::OpImageSparseSampleImplicitLod:
        case spv::OpImageSparseSampleExplicitLod: return upTo(5);
        case spv::OpImageGather:
        case spv::OpImageDrefGather:
        case spv::OpImageSampleDrefImplicitLod:
        case spv::OpImageSampleDrefExplicitLod:
        case spv::OpImageSampleProjDrefImplicitLod:
        case spv::OpImageSampleProjDrefExplicitLod:
        case spv::OpImageSparseGather:
        case spv::OpImageSparseDrefGather:
        case spv::OpImageSparseSampleDrefImplicitLod:
        case spv::OpImageSparseSampleDrefExplicitLod: return upTo(6);
        default: return upTo(code.size());
    }
}

bool Mentions(const Instruction& instruction, const auto& known) {
    const auto& code = instruction.words;
    const bool reduction = instruction.opcode == spv::OpGroupNonUniformBallotBitCount || (instruction.opcode >= spv::OpGroupNonUniformIAdd && instruction.opcode <= spv::OpGroupNonUniformLogicalXor);
    if (instruction.opcode == spv::OpExtInst || reduction) return std::any_of(code.begin() + 5, code.end(), known);
    const auto ids = OperandIds(instruction);
    return std::any_of(ids.begin(), ids.end(), known);
}

Parameters CornerParameters(const Module& module, spv::StorageClass storage) {
    Parameters found;
    for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
        const auto& code = module.instructions[i].words;
        if (module.instructions[i].opcode != spv::OpVariable || code.size() != 4 || code[3] != static_cast<std::uint32_t>(storage)) continue;
        const auto location = module.locations.find(code[2]);
        const auto pointer = module.Definition(code[1], spv::OpTypePointer, 4);
        if (location == module.locations.end() || pointer.empty() || !module.perPrimitive.contains(code[2])) continue;
        auto value = pointer[3];
        std::uint32_t elementCount = 0;
        if (storage == spv::StorageClassOutput) {
            const auto elements = module.Definition(value, spv::OpTypeArray, 4);
            if (elements.empty()) continue;
            value = elements[2];
            elementCount = elements[3];
        }
        if (module.IsCornerArray(value)) found[location->second] = {code[2], elementCount, 0u};
    }
    return found;
}

std::uint32_t TypeBytes(const Module& module, std::uint32_t id) {
    const auto found = module.definitions.find(id);
    if (found == module.definitions.end()) return 0u;
    const auto& type = found->second;
    switch (type[0] & 0xffffu) {
        case spv::OpTypeVector: return 4u * std::bit_ceil(type[3]);
        case spv::OpTypeArray: return TypeBytes(module, type[2]) * module.Constant(type[3]).value_or(0u);
        case spv::OpTypeStruct: {
            std::uint32_t bytes = 0;
            for (std::size_t member = 2; member < type.size(); ++member) bytes += TypeBytes(module, type[member]);
            return bytes;
        }
        default: return 4u;
    }
}

bool ReadComponents(const Module& module, Parameters& parameters) {
    std::unordered_map<std::uint32_t, Parameter*> variables;
    std::unordered_map<std::uint32_t, Parameter*> pointers;
    std::unordered_map<std::uint32_t, Parameter*> vectors;
    for (auto& [location, parameter] : parameters) variables[parameter.variable] = &parameter;
    const auto known = [&](std::uint32_t id) { return variables.contains(id) || pointers.contains(id) || vectors.contains(id); };
    for (std::uint32_t i = module.firstFunction; i < module.instructions.size(); ++i) {
        const auto& [opcode, code] = module.instructions[i];
        if ((opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) && code.size() >= 4 && variables.contains(code[3])) {
            auto& parameter = *variables[code[3]];
            const auto component = code.size() == 6 ? module.Constant(code[5]) : std::nullopt;
            if (component && *component < VectorComponents) parameter.components |= 1u << *component;
            else if (code.size() == 5) pointers[code[2]] = &parameter;
            else return false;
        } else if (opcode == spv::OpLoad && code.size() >= 4 && pointers.contains(code[3])) {
            vectors[code[2]] = pointers[code[3]];
        } else if (opcode == spv::OpCompositeExtract && code.size() == 5 && vectors.contains(code[3])) {
            vectors[code[3]]->components |= 1u << (code[4] & 3u);
        } else if (opcode == spv::OpVectorShuffle && code.size() > 5 && (vectors.contains(code[3]) || vectors.contains(code[4]))) {
            for (std::size_t word = 5; word < code.size(); ++word) {
                if (code[word] == 0xffffffffu) continue;
                const auto side = vectors.find(code[code[word] < VectorComponents ? 3 : 4]);
                if (side != vectors.end() && code[word] < 2u * VectorComponents) side->second->components |= 1u << (code[word] % VectorComponents);
            }
            if (!vectors.contains(code[3]) || !vectors.contains(code[4])) return false;
        } else if (Mentions(module.instructions[i], known)) {
            return false;
        }
    }
    return true;
}

class Trimmer {
public:
    Trimmer(const Module& module, const Parameters& parameters, spv::StorageClass storage) : module(module), storage(storage) {
        for (const auto& [location, parameter] : parameters) {
            auto& target = targets[parameter.variable];
            for (std::uint32_t component = 0; component < VectorComponents; ++component) {
                if ((parameter.components >> component & 1u) != 0u) target.components.push_back(component);
            }
            target.elementCount = parameter.elementCount;
        }
        for (const auto& instruction : module.instructions) {
            const auto& code = instruction.words;
            if (instruction.opcode == spv::OpTypeFloat && module.IsFloat(code[1])) floatType = code[1];
            if (instruction.opcode == spv::OpTypeVector && module.IsFloat(code[2])) vectorTypes[code[3]] = code[1];
            if (instruction.opcode == spv::OpTypeInt && code[2] == 32u) integerType = code[1];
            if (instruction.opcode != spv::OpConstant || code.size() != 4) continue;
            const auto type = module.Definition(code[1], spv::OpTypeInt, 4);
            if (!type.empty() && type[2] == 32u) integers.try_emplace(code[3], code[2]);
        }
        output.bound = module.words[3];
        output.words.reserve(module.words.size() + 1024u);
        output.Copy(module.words.subspan(0, HeaderWords));
    }

    std::vector<std::uint32_t> Run() {
        for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
            if (module.instructions[i].opcode != spv::OpVariable) output.Copy(module.instructions[i].words);
        }
        DefineVariables();
        for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
            const auto& [opcode, code] = module.instructions[i];
            if (opcode == spv::OpVariable && !targets.contains(code[2])) output.Copy(code);
        }
        for (std::uint32_t i = module.firstFunction; i < module.instructions.size(); ++i) Rewrite(module.instructions[i]);
        output.words[3] = output.bound;
        return std::move(output.words);
    }

private:
    struct Target {
        std::vector<std::uint32_t> components;
        std::uint32_t elementCount = 0;
        std::uint32_t value = 0;
        std::uint32_t corners = 0;
        std::uint32_t valuePointer = 0;
        std::uint32_t cornersPointer = 0;
    };

    const Module& module;
    spv::StorageClass storage;
    std::map<std::uint32_t, Target> targets;
    std::unordered_map<std::uint32_t, const Target*> pointers;
    std::map<std::uint32_t, std::uint32_t> vectorTypes;
    std::unordered_map<std::uint32_t, std::uint32_t> integers;
    std::uint32_t floatType = 0;
    std::uint32_t integerType = 0;
    std::uint32_t zero = 0;
    Append output{{}, 0};

    std::uint32_t Pointer(std::uint32_t type) {
        const auto id = output.Id();
        output.Emit(spv::OpTypePointer, {id, static_cast<std::uint32_t>(storage), type});
        return id;
    }

    std::uint32_t Integer(std::uint32_t value) {
        auto& id = integers[value];
        if (id == 0u) {
            id = output.Id();
            output.Emit(spv::OpConstant, {integerType, id, value});
        }
        return id;
    }

    std::uint32_t VectorType(std::uint32_t components) {
        if (components == 1u) return floatType;
        auto& id = vectorTypes[components];
        if (id == 0u) {
            id = output.Id();
            output.Emit(spv::OpTypeVector, {id, floatType, components});
        }
        return id;
    }

    void DefineVariables() {
        for (std::uint32_t component = 0; component < VectorComponents; ++component) static_cast<void>(Integer(component));
        zero = output.Id();
        output.Emit(spv::OpConstantNull, {floatType, zero});
        std::vector<std::uint32_t> order;
        for (const auto& [variable, target] : targets) order.push_back(variable);
        std::ranges::stable_sort(order, std::ranges::greater{}, [&](std::uint32_t variable) { return targets[variable].components.size(); });
        for (const auto variable : order) {
            auto& target = targets[variable];
            target.value = VectorType(static_cast<std::uint32_t>(target.components.size()));
            target.valuePointer = Pointer(target.value);
            target.corners = output.Id();
            output.Emit(spv::OpTypeArray, {target.corners, target.value, Integer(Corners)});
            target.cornersPointer = Pointer(target.corners);
            auto pointer = target.cornersPointer;
            if (target.elementCount != 0u) {
                const auto elements = output.Id();
                output.Emit(spv::OpTypeArray, {elements, target.corners, target.elementCount});
                pointer = Pointer(elements);
            }
            output.Emit(spv::OpVariable, {pointer, variable, static_cast<std::uint32_t>(storage)});
        }
    }

    void Rewrite(const Instruction& instruction) {
        const auto& [opcode, code] = instruction;
        const auto target = code.size() >= 4 && (opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) ? targets.find(code[3]) : targets.end();
        if (target != targets.end()) {
            Chain(opcode, code, target->second);
        } else if (opcode == spv::OpLoad && pointers.contains(code[3])) {
            Load(code, *pointers[code[3]]);
        } else if (opcode == spv::OpStore && pointers.contains(code[1])) {
            Store(code, *pointers[code[1]]);
        } else {
            output.Copy(code);
        }
    }

    void Chain(std::uint32_t opcode, std::span<const std::uint32_t> code, const Target& target) {
        if (code.size() == 5) {
            pointers[code[2]] = &target;
            output.Emit(opcode, {storage == spv::StorageClassOutput ? target.cornersPointer : target.valuePointer, code[2], code[3], code[4]});
            return;
        }
        if (target.components.size() == 1u) {
            output.Emit(opcode, {code[1], code[2], code[3], code[4]});
            return;
        }
        const auto place = std::ranges::find(target.components, module.Constant(code[5]).value());
        output.Emit(opcode, {code[1], code[2], code[3], code[4], Integer(static_cast<std::uint32_t>(place - target.components.begin()))});
    }

    void Load(std::span<const std::uint32_t> code, const Target& target) {
        const auto loaded = output.Id();
        output.Emit(spv::OpLoad, {target.value, loaded, code[3]});
        std::array<std::uint32_t, VectorComponents> parts{zero, zero, zero, zero};
        for (std::uint32_t place = 0; place < target.components.size(); ++place) {
            auto part = loaded;
            if (target.components.size() != 1u) {
                part = output.Id();
                output.Emit(spv::OpCompositeExtract, {floatType, part, loaded, place});
            }
            parts[target.components[place]] = part;
        }
        output.Emit(spv::OpCompositeConstruct, {code[1], code[2]}, parts);
    }

    void Store(std::span<const std::uint32_t> code, const Target& target) {
        std::array<std::uint32_t, Corners> corners{};
        for (std::uint32_t corner = 0; corner < Corners; ++corner) {
            corners[corner] = output.Id();
            if (target.components.size() == 1u) {
                output.Emit(spv::OpCompositeExtract, {floatType, corners[corner], code[2], corner, target.components.front()});
                continue;
            }
            const auto whole = output.Id();
            output.Emit(spv::OpCompositeExtract, {vectorTypes.at(VectorComponents), whole, code[2], corner});
            output.Emit(spv::OpVectorShuffle, {target.value, corners[corner], whole, whole}, target.components);
        }
        const auto packed = output.Id();
        output.Emit(spv::OpCompositeConstruct, {target.corners, packed}, corners);
        output.Emit(spv::OpStore, {code[1], packed});
    }
};

bool WritesWholeCorners(const Module& module, const Parameters& parameters) {
    std::set<std::uint32_t> variables;
    std::set<std::uint32_t> pointers;
    for (const auto& [location, parameter] : parameters) variables.insert(parameter.variable);
    for (std::uint32_t i = module.firstFunction; i < module.instructions.size(); ++i) {
        const auto& [opcode, code] = module.instructions[i];
        if ((opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) && code.size() == 5 && variables.contains(code[3])) {
            pointers.insert(code[2]);
        } else if (opcode == spv::OpStore && code.size() == 3 && pointers.contains(code[1])) {
            continue;
        } else if (Mentions(module.instructions[i], [&](std::uint32_t id) { return variables.contains(id) || pointers.contains(id); })) {
            return false;
        }
    }
    return true;
}

}

std::uint64_t MeshOutputBytes(std::span<const std::uint32_t> mesh) {
    const Module module(mesh);
    std::uint64_t bytes = 0;
    for (std::uint32_t i = 0; i < module.firstFunction; ++i) {
        const auto& code = module.instructions[i].words;
        if (module.instructions[i].opcode != spv::OpVariable || code[3] != spv::StorageClassOutput) continue;
        const auto pointer = module.Definition(code[1], spv::OpTypePointer, 4);
        const auto elements = pointer.empty() ? pointer : module.Definition(pointer[3], spv::OpTypeArray, 4);
        if (elements.empty()) continue;
        const auto element = module.Definition(elements[2], spv::OpTypeVector, 4);
        const bool indices = !element.empty() && !module.IsFloat(element[2]);
        bytes += static_cast<std::uint64_t>(indices ? 4u : TypeBytes(module, elements[2])) * module.Constant(elements[3]).value_or(0u);
    }
    return bytes;
}

std::uint64_t MeshOutputByteLimit(std::uint32_t reported) {
    static const std::uint64_t override = [] {
        const char* value = std::getenv("APS5_MESH_OUTPUT_LIMIT");
        return value == nullptr ? 0ull : std::strtoull(value, nullptr, 10);
    }();
    return override != 0u ? override : reported;
}

std::optional<TrimmedMeshInterface> TrimMeshInterface(std::span<const std::uint32_t> mesh, std::span<const std::uint32_t> fragment) {
    const Module meshModule(mesh);
    const Module fragmentModule(fragment);
    auto inputs = CornerParameters(fragmentModule, spv::StorageClassInput);
    auto outputs = CornerParameters(meshModule, spv::StorageClassOutput);
    std::erase_if(inputs, [&](const auto& input) { return !outputs.contains(input.first); });
    std::erase_if(outputs, [&](const auto& output) { return !inputs.contains(output.first); });
    if (inputs.empty() || !ReadComponents(fragmentModule, inputs) || !WritesWholeCorners(meshModule, outputs)) return std::nullopt;
    TrimmedMeshInterface trimmed;
    for (auto& [location, input] : inputs) {
        if (input.components == 0u) input.components = 1u;
        outputs[location].components = input.components;
        trimmed.kept += (trimmed.kept.empty() ? "" : ", ") + std::to_string(location) + ":";
        for (std::uint32_t component = 0; component < VectorComponents; ++component) {
            if ((input.components >> component & 1u) != 0u) trimmed.kept += "xyzw"[component];
        }
    }
    if (std::ranges::all_of(inputs, [](const auto& input) { return input.second.components == AllComponents; })) return std::nullopt;
    trimmed.mesh = Trimmer(meshModule, outputs, spv::StorageClassOutput).Run();
    trimmed.fragment = Trimmer(fragmentModule, inputs, spv::StorageClassInput).Run();
    return trimmed;
}

}
