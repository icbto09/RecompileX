#include "prx/libSceAgcDriver/Graphics/include/SharedAtomicOrder.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <spirv/unified1/spirv.hpp>
#include <unordered_map>
#include <unordered_set>

namespace AgcDriver::Graphics {

namespace {

constexpr std::size_t HeaderWords = 5;
constexpr std::size_t BoundWord = 3;
constexpr std::size_t AtomicAddWords = 7;
constexpr std::size_t ElementChainWords = 5;

struct Instruction {
    std::size_t at;
    std::uint32_t opcode;
    std::span<const std::uint32_t> words;
};

struct Element {
    std::uint32_t pointerType;
    std::uint32_t base;
    std::uint32_t index;
};

struct Atomic {
    std::uint32_t type;
    std::uint32_t result;
    Element element;
    std::uint32_t scope;
    std::uint32_t semantics;
    std::uint32_t value;
};

using FunctionKey = std::array<std::uint32_t, 5>;

FunctionKey keyOf(const Atomic& atomic) {
    return {atomic.type, atomic.element.pointerType, atomic.element.base, atomic.scope, atomic.semantics};
}

std::vector<Instruction> decode(std::span<const std::uint32_t> spirv) {
    std::vector<Instruction> instructions;
    for (std::size_t cursor = HeaderWords; cursor < spirv.size();) {
        const auto length = spirv[cursor] >> 16u;
        if (length == 0u || cursor + length > spirv.size()) return {};
        instructions.push_back({cursor, spirv[cursor] & 0xffffu, spirv.subspan(cursor, length)});
        cursor += length;
    }
    return instructions;
}

void emit(std::vector<std::uint32_t>& words, spv::Op opcode, std::initializer_list<std::uint32_t> operands) {
    words.push_back(static_cast<std::uint32_t>((operands.size() + 1u) << 16u) | static_cast<std::uint32_t>(opcode));
    words.insert(words.end(), operands);
}

struct SharedTypes {
    std::uint32_t boolean = 0;
    std::uint32_t scope = 0;
    std::uint32_t zero = 0;
    std::map<std::uint32_t, std::uint32_t> functionTypes;
    std::map<std::uint32_t, std::uint32_t> variableTypes;
};

void emitOrderedAdd(std::vector<std::uint32_t>& words, const FunctionKey& key, std::uint32_t function, const SharedTypes& types, std::uint32_t& bound) {
    const auto [type, pointerType, base, atomicScope, semantics] = key;
    const auto next = [&] { return bound++; };
    const auto index = next(), value = next(), entry = next(), kept = next(), header = next(), body = next(), first = next(), same = next();
    const auto take = next(), total = next(), before = next(), leads = next(), add = next(), pointer = next(), old = next(), added = next(), mine = next(), shared = next(), result = next();
    const auto skip = next(), again = next(), finished = next(), returned = next();
    emit(words, spv::OpFunction, {type, function, spv::FunctionControlMaskNone, types.functionTypes.at(type)});
    emit(words, spv::OpFunctionParameter, {type, index});
    emit(words, spv::OpFunctionParameter, {type, value});
    emit(words, spv::OpLabel, {entry});
    emit(words, spv::OpVariable, {types.variableTypes.at(type), kept, spv::StorageClassFunction});
    emit(words, spv::OpBranch, {header});
    emit(words, spv::OpLabel, {header});
    emit(words, spv::OpLoopMerge, {finished, again, spv::LoopControlMaskNone});
    emit(words, spv::OpBranch, {body});
    emit(words, spv::OpLabel, {body});
    emit(words, spv::OpGroupNonUniformBroadcastFirst, {type, first, types.scope, index});
    emit(words, spv::OpIEqual, {types.boolean, same, index, first});
    emit(words, spv::OpSelectionMerge, {skip, spv::SelectionControlMaskNone});
    emit(words, spv::OpBranchConditional, {same, take, skip});
    emit(words, spv::OpLabel, {take});
    emit(words, spv::OpGroupNonUniformIAdd, {type, total, types.scope, spv::GroupOperationReduce, value});
    emit(words, spv::OpGroupNonUniformIAdd, {type, before, types.scope, spv::GroupOperationExclusiveScan, value});
    emit(words, spv::OpGroupNonUniformElect, {types.boolean, leads, types.scope});
    emit(words, spv::OpSelectionMerge, {added, spv::SelectionControlMaskNone});
    emit(words, spv::OpBranchConditional, {leads, add, added});
    emit(words, spv::OpLabel, {add});
    emit(words, spv::OpAccessChain, {pointerType, pointer, base, first});
    emit(words, spv::OpAtomicIAdd, {type, old, pointer, atomicScope, semantics, total});
    emit(words, spv::OpBranch, {added});
    emit(words, spv::OpLabel, {added});
    emit(words, spv::OpPhi, {type, mine, old, add, types.zero, take});
    emit(words, spv::OpGroupNonUniformBroadcastFirst, {type, shared, types.scope, mine});
    emit(words, spv::OpIAdd, {type, result, shared, before});
    emit(words, spv::OpStore, {kept, result});
    emit(words, spv::OpBranch, {finished});
    emit(words, spv::OpLabel, {skip});
    emit(words, spv::OpBranch, {again});
    emit(words, spv::OpLabel, {again});
    emit(words, spv::OpBranch, {header});
    emit(words, spv::OpLabel, {finished});
    emit(words, spv::OpLoad, {type, returned, kept});
    emit(words, spv::OpReturnValue, {returned});
    emit(words, spv::OpFunctionEnd, {});
}

std::vector<Atomic> returningAdds(const std::vector<Instruction>& instructions) {
    std::unordered_set<std::uint32_t> wordTypes;
    std::unordered_set<std::uint32_t> sharedTypes;
    std::unordered_set<std::uint32_t> sharedVariables;
    std::unordered_map<std::uint32_t, Element> elements;
    std::unordered_map<std::uint32_t, std::uint32_t> uses;
    std::vector<Atomic> atomics;
    for (const auto& [at, opcode, words] : instructions) {
        if (opcode == spv::OpTypeInt && words.size() == 4u && words[2] == 32u) wordTypes.insert(words[1]);
        else if (opcode == spv::OpTypePointer && words.size() == 4u && words[2] == spv::StorageClassWorkgroup && wordTypes.contains(words[3])) sharedTypes.insert(words[1]);
        else if (opcode == spv::OpVariable && words.size() >= 4u && words[3] == spv::StorageClassWorkgroup) sharedVariables.insert(words[2]);
        else if ((opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) && words.size() == ElementChainWords && sharedTypes.contains(words[1]) && sharedVariables.contains(words[3])) elements.insert({words[2], {words[1], words[3], words[4]}});
        else if (opcode == spv::OpAtomicIAdd && words.size() == AtomicAddWords && wordTypes.contains(words[1])) {
            if (const auto element = elements.find(words[3]); element != elements.end()) atomics.push_back({words[1], words[2], element->second, words[4], words[5], words[6]});
        }
        if (opcode == spv::OpName || opcode == spv::OpMemberName || opcode == spv::OpDecorate || opcode == spv::OpString || opcode == spv::OpSource) continue;
        for (std::size_t index = 1; index < words.size(); ++index) ++uses[words[index]];
    }
    std::erase_if(atomics, [&](const Atomic& atomic) { return uses[atomic.result] < 2u; });
    return atomics;
}

}

bool OrdersSharedAtomics() {
    static const bool enabled = [] {
#ifdef __APPLE__
        constexpr bool Default = true;
#else
        constexpr bool Default = false;
#endif
        const char* text = std::getenv("APS5_ORDERED_SHARED_ATOMICS");
        return text != nullptr && *text != '\0' ? std::strcmp(text, "0") != 0 : Default;
    }();
    return enabled;
}

std::optional<OrderedModule> OrderSharedAtomics(std::span<const std::uint32_t> spirv) {
    if (spirv.size() <= HeaderWords || spirv[0] != spv::MagicNumber) return std::nullopt;
    const auto instructions = decode(spirv);
    const auto atomics = returningAdds(instructions);
    if (atomics.empty()) return std::nullopt;

    std::uint32_t bound = spirv[BoundWord];
    std::unordered_map<std::uint32_t, const Atomic*> byResult;
    std::map<FunctionKey, std::uint32_t> functions;
    SharedTypes types;
    for (const auto& atomic : atomics) {
        byResult.insert({atomic.result, &atomic});
        if (functions.insert({keyOf(atomic), bound}).second) ++bound;
    }
    std::unordered_set<std::uint32_t> capabilities;
    for (const auto& [at, opcode, words] : instructions) {
        if (opcode == spv::OpCapability && words.size() == 2u) capabilities.insert(words[1]);
        else if (opcode == spv::OpTypeBool && words.size() == 2u) types.boolean = words[1];
        else if (opcode == spv::OpTypeFunction && words.size() == 5u && words[2] == words[3] && words[2] == words[4]) types.functionTypes.insert({words[2], words[1]});
    }
    std::vector<std::uint32_t> declarations;
    if (types.boolean == 0u) {
        types.boolean = bound++;
        emit(declarations, spv::OpTypeBool, {types.boolean});
    }
    const auto constantType = atomics.front().type;
    types.scope = bound++;
    emit(declarations, spv::OpConstant, {constantType, types.scope, spv::ScopeSubgroup});
    types.zero = bound++;
    emit(declarations, spv::OpConstant, {constantType, types.zero, 0u});
    for (const auto& [key, function] : functions) {
        const auto type = key[0];
        if (type != constantType) return std::nullopt;
        if (!types.functionTypes.contains(type)) {
            types.functionTypes.insert({type, bound});
            emit(declarations, spv::OpTypeFunction, {bound++, type, type, type});
        }
        if (!types.variableTypes.contains(type)) {
            types.variableTypes.insert({type, bound});
            emit(declarations, spv::OpTypePointer, {bound++, spv::StorageClassFunction, type});
        }
    }

    OrderedModule ordered;
    ordered.atomics = atomics.size();
    auto& words = ordered.words;
    words.reserve(spirv.size() + 128u * (functions.size() + 1u));
    words.insert(words.end(), spirv.begin(), spirv.begin() + HeaderWords);
    bool declared = false;
    bool capable = false;
    for (const auto& [at, opcode, instruction] : instructions) {
        if (!capable && opcode != spv::OpCapability) {
            for (const auto capability : {spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformArithmetic, spv::CapabilityGroupNonUniformBallot}) {
                if (!capabilities.contains(capability)) emit(words, spv::OpCapability, {static_cast<std::uint32_t>(capability)});
            }
            capable = true;
        }
        if (!declared && opcode == spv::OpFunction) {
            words.insert(words.end(), declarations.begin(), declarations.end());
            declared = true;
        }
        if (opcode == spv::OpAtomicIAdd && instruction.size() == AtomicAddWords) {
            if (const auto found = byResult.find(instruction[2]); found != byResult.end()) {
                const auto& atomic = *found->second;
                emit(words, spv::OpFunctionCall, {atomic.type, atomic.result, functions.at(keyOf(atomic)), atomic.element.index, atomic.value});
                continue;
            }
        }
        words.insert(words.end(), instruction.begin(), instruction.end());
    }
    for (const auto& [key, function] : functions) emitOrderedAdd(words, key, function, types, bound);
    words[BoundWord] = bound;
    return ordered;
}

}
