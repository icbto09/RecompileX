#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SPIRVINTERFACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SPIRVINTERFACE_HPP

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <set>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace AgcDriver::Graphics::SpirvInterface {

inline constexpr std::uint32_t HeaderWords = 5;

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
    std::uint32_t firstFunction = 0;

    explicit Module(std::span<const std::uint32_t> source) : words(source) {
        if (words.size() < HeaderWords || words[0] != spv::MagicNumber) throw std::runtime_error("shader interface: not a SPIR-V module");
        bool functions = false;
        for (std::size_t cursor = HeaderWords; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            if (count == 0u || cursor + count > words.size()) throw std::runtime_error("shader interface: malformed SPIR-V instruction");
            const Instruction instruction{words[cursor] & 0xffffu, words.subspan(cursor, count)};
            if (instruction.opcode == spv::OpFunction && !functions) {
                functions = true;
                firstFunction = static_cast<std::uint32_t>(instructions.size());
            }
            instructions.push_back(instruction);
            Note(instruction, functions);
            cursor += count;
        }
        if (!functions) throw std::runtime_error("shader interface: the SPIR-V module has no function");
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

private:
    void Note(const Instruction& instruction, bool functions) {
        const auto& code = instruction.words;
        switch (instruction.opcode) {
            case spv::OpDecorate:
                if (code.size() == 4 && code[2] == spv::DecorationLocation) locations[code[1]] = code[3];
                if (code.size() == 3 && code[2] == spv::DecorationPerPrimitiveEXT) perPrimitive.insert(code[1]);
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

inline std::span<const std::uint32_t> OperandIds(const Instruction& instruction) {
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

inline bool Mentions(const Instruction& instruction, const auto& known) {
    const auto& code = instruction.words;
    const bool reduction = instruction.opcode == spv::OpGroupNonUniformBallotBitCount || (instruction.opcode >= spv::OpGroupNonUniformIAdd && instruction.opcode <= spv::OpGroupNonUniformLogicalXor);
    if (instruction.opcode == spv::OpExtInst || reduction) return std::any_of(code.begin() + 5, code.end(), known);
    const auto ids = OperandIds(instruction);
    return std::any_of(ids.begin(), ids.end(), known);
}

}

#endif
