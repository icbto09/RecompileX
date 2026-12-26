#include "prx/libSceAgcDriver/Graphics/include/SpirvLoops.hpp"
#include "RuntimeAbi.hpp"
#include <algorithm>
#include <spirv/unified1/spirv.hpp>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

constexpr std::size_t HeaderWords = 5;

bool sharedStorage(std::uint32_t storage) {
    return storage == spv::StorageClassStorageBuffer || storage == spv::StorageClassPhysicalStorageBuffer || storage == spv::StorageClassUniform || storage == spv::StorageClassImage;
}

bool atomicOperation(std::uint32_t opcode) {
    return (opcode >= spv::OpAtomicLoad && opcode <= spv::OpAtomicXor) || opcode == spv::OpAtomicFMinEXT || opcode == spv::OpAtomicFMaxEXT || opcode == spv::OpAtomicFAddEXT;
}

bool addressArithmetic(std::uint32_t opcode) {
    switch (opcode) {
        case spv::OpLoad:
        case spv::OpConvertUToPtr:
        case spv::OpUConvert:
        case spv::OpBitcast:
        case spv::OpCopyObject:
        case spv::OpCompositeConstruct:
        case spv::OpCompositeExtract:
        case spv::OpIAdd:
        case spv::OpISub:
        case spv::OpBitwiseOr:
        case spv::OpShiftLeftLogical:
        case spv::OpSelect:
        case spv::OpPhi:
            return true;
        default:
            return false;
    }
}

std::vector<std::uint32_t> valueOperands(const SpirvInstruction& instruction) {
    const auto words = instruction.words;
    const auto from = [&](std::size_t first) { return first < words.size() ? std::vector<std::uint32_t>(words.begin() + static_cast<std::ptrdiff_t>(first), words.end()) : std::vector<std::uint32_t>{}; };
    switch (instruction.opcode) {
        case spv::OpLoad:
        case spv::OpCompositeExtract:
            return {words[3]};
        case spv::OpCompositeInsert:
        case spv::OpVectorShuffle:
            return {words[3], words[4]};
        case spv::OpExtInst:
        case spv::OpGroupNonUniformIAdd:
        case spv::OpGroupNonUniformBallotBitCount:
            return from(5);
        case spv::OpFunctionCall:
            return from(4);
        case spv::OpPhi: {
            std::vector<std::uint32_t> values;
            for (std::size_t index = 3; index + 1u < words.size(); index += 2u) values.push_back(words[index]);
            return values;
        }
        case spv::OpVariable:
            return {};
        default:
            return from(3);
    }
}

void merge(SpirvLoops::Effects& into, const SpirvLoops::Effects& other) {
    into.reads |= other.reads;
    into.waits |= other.waits;
    into.stores |= other.stores;
    into.atomics |= other.atomics;
}

bool same(const SpirvLoops::Effects& left, const SpirvLoops::Effects& right) {
    return left.reads == right.reads && left.waits == right.waits && left.stores == right.stores && left.atomics == right.atomics;
}

}

std::vector<SpirvInstruction> DecodeSpirv(std::span<const std::uint32_t> spirv) {
    std::vector<SpirvInstruction> instructions;
    if (spirv.size() <= HeaderWords || spirv[0] != spv::MagicNumber) return instructions;
    for (std::size_t cursor = HeaderWords; cursor < spirv.size();) {
        const auto length = spirv[cursor] >> 16u;
        if (length == 0u || cursor + length > spirv.size()) return {};
        instructions.push_back({cursor, spirv[cursor] & 0xffffu, spirv.subspan(cursor, length)});
        cursor += length;
    }
    return instructions;
}

SpirvLoops::SpirvLoops(std::span<const std::uint32_t> spirv) : instructions(DecodeSpirv(spirv)) {
    std::unordered_map<std::uint32_t, std::uint32_t> pointerTypes;
    std::unordered_set<std::uint32_t> types;
    for (std::size_t index = 0; index < instructions.size(); ++index) {
        const auto& [at, opcode, words] = instructions[index];
        if (opcode >= spv::OpTypeVoid && opcode <= spv::OpTypeForwardPointer && words.size() > 1u) {
            types.insert(words[1]);
            if (opcode == spv::OpTypePointer && words.size() > 2u) pointerTypes.insert({words[1], words[2]});
        } else if (opcode == spv::OpEntryPoint && words.size() > 2u) entry = words[2];
        else if (opcode == spv::OpDecorate && words.size() == 4u && words[2] == spv::DecorationBinding && words[3] == static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::FaultBuffer)) faultVariable = words[1];
        else if (words.size() > 2u && types.contains(words[1])) {
            definitions.insert({words[2], index});
            if (const auto pointer = pointerTypes.find(words[1]); pointer != pointerTypes.end()) pointerStorage.insert({words[2], pointer->second});
        }
    }
    effects.resize(instructions.size());
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> calls;
    std::uint32_t function = 0;
    for (std::size_t index = 0; index < instructions.size(); ++index) {
        const auto& [at, opcode, words] = instructions[index];
        if (opcode == spv::OpFunction && words.size() > 2u) {
            function = words[2];
            functions.try_emplace(function);
        } else if (opcode == spv::OpFunctionEnd) function = 0;
        else if (function == 0u) continue;
        else if (opcode == spv::OpFunctionCall && words.size() > 3u) calls[function].push_back(words[3]);
        else merge(functions[function], effects[index] = effectsOf(index));
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& [caller, callees] : calls) {
            auto combined = functions[caller];
            for (const auto callee : callees) merge(combined, functions[callee]);
            if (same(combined, functions[caller])) continue;
            functions[caller] = combined;
            changed = true;
        }
    }
    for (std::size_t index = 0; index < instructions.size(); ++index) {
        if (instructions[index].opcode != spv::OpFunctionCall || instructions[index].words.size() < 4u) continue;
        if (const auto called = functions.find(instructions[index].words[3]); called != functions.end()) effects[index] = called->second;
    }
    findLoops();
}

void SpirvLoops::findLoops() {
    struct Merge {
        std::uint32_t header;
        std::uint32_t merge;
        std::uint32_t again;
    };
    std::vector<Merge> merges;
    blockOf.resize(instructions.size());
    bool inEntry = false;
    std::uint32_t label = 0;
    for (std::size_t index = 0; index < instructions.size(); ++index) {
        const auto& [at, opcode, words] = instructions[index];
        if (opcode == spv::OpFunction && words.size() > 2u) inEntry = words[2] == entry;
        else if (!inEntry) continue;
        else if (opcode == spv::OpFunctionEnd) inEntry = false;
        else if (opcode == spv::OpLabel) {
            label = words[1];
            blocks[label].begin = index;
        } else if (opcode == spv::OpLoopMerge) merges.push_back({label, words[1], words[2]});
        if (!inEntry || label == 0u) continue;
        blockOf[index] = label;
        blocks[label].end = index + 1u;
        auto& after = blocks[label].after;
        if (opcode == spv::OpBranch) after.push_back(words[1]);
        else if (opcode == spv::OpBranchConditional) after.insert(after.end(), {words[2], words[3]});
        else if (opcode == spv::OpSwitch) {
            after.push_back(words[2]);
            for (std::size_t target = 4; target < words.size(); target += 2u) after.push_back(words[target]);
        }
    }
    for (auto& [id, block] : blocks) {
        std::sort(block.after.begin(), block.after.end());
        block.after.erase(std::unique(block.after.begin(), block.after.end()), block.after.end());
    }
    for (const auto& [id, block] : blocks) {
        for (const auto after : block.after) {
            if (const auto target = blocks.find(after); target != blocks.end()) target->second.before.push_back(id);
        }
    }
    for (const auto& [header, mergeTarget, again] : merges) {
        if (!blocks.contains(mergeTarget) || !blocks.contains(again)) continue;
        SpirvLoop loop;
        loop.header = header;
        loop.merge = mergeTarget;
        loop.headerLabel = blocks.at(header).begin;
        loop.mergeLabel = blocks.at(mergeTarget).begin;
        std::unordered_set<std::uint32_t> seen{header, mergeTarget};
        std::vector<std::uint32_t> pending{again};
        while (!pending.empty() && loop.repeats == 0u) {
            const auto id = pending.back();
            pending.pop_back();
            const auto block = blocks.find(id);
            if (block == blocks.end() || (id != header && !seen.insert(id).second)) continue;
            const auto& after = block->second.after;
            if (std::find(after.begin(), after.end(), header) != after.end()) loop.repeats = id;
            pending.insert(pending.end(), after.begin(), after.end());
        }
        loop.blocks.insert(header);
        if (loop.repeats != 0u) pending.assign(1u, loop.repeats);
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            if (!loop.blocks.insert(id).second) continue;
            const auto& before = blocks.at(id).before;
            pending.insert(pending.end(), before.begin(), before.end());
        }
        for (const auto id : loop.blocks) {
            const auto& block = blocks.at(id);
            for (auto index = block.begin; index < block.end; ++index) loop.instructions.push_back(index);
            const auto last = block.end - 1u;
            const auto words = instructions[last].words;
            if (instructions[last].opcode == spv::OpBranchConditional && (words[2] == mergeTarget) != (words[3] == mergeTarget)) loop.exits.push_back(last);
        }
        std::sort(loop.instructions.begin(), loop.instructions.end());
        std::sort(loop.exits.begin(), loop.exits.end());
        loops.push_back(std::move(loop));
    }
}

std::vector<std::uint32_t> SpirvLoops::Before(std::uint32_t block) const {
    const auto found = blocks.find(block);
    return found != blocks.end() ? found->second.before : std::vector<std::uint32_t>{};
}

std::uint32_t SpirvLoops::storageOf(std::uint32_t pointer) const {
    const auto found = pointerStorage.find(pointer);
    return found != pointerStorage.end() ? found->second : static_cast<std::uint32_t>(spv::StorageClassFunction);
}

bool SpirvLoops::ownRecord(std::uint32_t pointer) const {
    if (faultVariable == 0u) return false;
    std::vector<std::uint32_t> pending{pointer};
    std::unordered_set<std::uint32_t> seen;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (id == faultVariable) return true;
        if (!seen.insert(id).second) continue;
        const auto definition = definitions.find(id);
        if (definition == definitions.end()) continue;
        const auto& instruction = instructions[definition->second];
        if (instruction.opcode == spv::OpAccessChain || instruction.opcode == spv::OpInBoundsAccessChain) pending.push_back(instruction.words[3]);
        else if (addressArithmetic(instruction.opcode)) {
            for (const auto operand : valueOperands(instruction)) pending.push_back(operand);
        }
    }
    return false;
}

SpirvLoops::Effects SpirvLoops::effectsOf(std::size_t index) const {
    const auto& [at, opcode, words] = instructions[index];
    Effects found;
    if (opcode == spv::OpLoad && words.size() > 3u) {
        if (!sharedStorage(storageOf(words[3]))) return found;
        found.reads = true;
        found.waits = words.size() > 4u && (words[4] & spv::MemoryAccessVolatileMask) != 0u;
    } else if (opcode == spv::OpStore && words.size() > 2u) found.stores = sharedStorage(storageOf(words[1])) && !ownRecord(words[1]);
    else if (opcode == spv::OpImageWrite) found.stores = true;
    else if (opcode == spv::OpImageRead) found.reads = true;
    else if (atomicOperation(opcode)) {
        const auto pointer = opcode == spv::OpAtomicStore ? words[1] : words[3];
        if (!sharedStorage(storageOf(pointer)) || ownRecord(pointer)) return found;
        if (opcode == spv::OpAtomicLoad) found.reads = found.waits = true;
        else found.atomics = true;
    }
    return found;
}

SpirvLoops::Effects SpirvLoops::InLoop(const SpirvLoop& loop) const {
    Effects combined;
    for (const auto index : loop.instructions) merge(combined, effects[index]);
    return combined;
}

bool SpirvLoops::dependsOn(std::uint32_t value, const SpirvLoop& loop, const std::unordered_set<std::uint32_t>& wanted, bool throughRead) const {
    std::vector<std::pair<std::uint32_t, bool>> pending{{value, !throughRead}};
    std::unordered_set<std::uint64_t> seen;
    while (!pending.empty()) {
        const auto [id, read] = pending.back();
        pending.pop_back();
        if (read && wanted.contains(id)) return true;
        if (!seen.insert(static_cast<std::uint64_t>(id) << 1u | (read ? 1u : 0u)).second) continue;
        const auto definition = definitions.find(id);
        if (definition == definitions.end() || !loop.blocks.contains(blockOf[definition->second])) continue;
        const bool reads = read || effects[definition->second].reads;
        for (const auto operand : valueOperands(instructions[definition->second])) pending.emplace_back(operand, reads);
    }
    return false;
}

bool SpirvLoops::WaitsForOthers(const SpirvLoop& loop) const {
    const auto combined = InLoop(loop);
    if (!combined.waits || combined.stores || combined.atomics) return false;
    std::unordered_set<std::uint32_t> waited;
    for (const auto index : loop.instructions) {
        if (effects[index].waits && instructions[index].words.size() > 2u) waited.insert(instructions[index].words[2]);
    }
    return std::any_of(loop.exits.begin(), loop.exits.end(), [&](std::size_t exit) { return dependsOn(instructions[exit].words[1], loop, waited, false); });
}

bool SpirvLoops::FollowsMemory(const SpirvLoop& loop) const {
    for (auto index = loop.headerLabel + 1u; instructions[index].opcode == spv::OpPhi; ++index) {
        const auto words = instructions[index].words;
        for (std::size_t operand = 3; operand + 1u < words.size(); operand += 2u) {
            if (words[operand + 1u] == loop.repeats && dependsOn(words[operand], loop, {words[2]}, true)) return true;
        }
    }
    return false;
}

}
