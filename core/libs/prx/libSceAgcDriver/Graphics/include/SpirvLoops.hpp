#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SPIRVLOOPS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SPIRVLOOPS_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::Graphics {

struct SpirvInstruction {
    std::size_t at = 0;
    std::uint32_t opcode = 0;
    std::span<const std::uint32_t> words;
};

std::vector<SpirvInstruction> DecodeSpirv(std::span<const std::uint32_t> spirv);

struct SpirvLoop {
    std::uint32_t header = 0;
    std::uint32_t merge = 0;
    std::size_t headerLabel = 0;
    std::size_t mergeLabel = 0;
    std::uint32_t repeats = 0;
    std::vector<std::size_t> exits;
    std::vector<std::size_t> instructions;
    std::unordered_set<std::uint32_t> blocks;
};

class SpirvLoops {
public:
    struct Effects {
        bool reads = false;
        bool waits = false;
        bool stores = false;
        bool atomics = false;
    };

    explicit SpirvLoops(std::span<const std::uint32_t> spirv);

    [[nodiscard]] bool Valid() const { return !instructions.empty() && entry != 0u; }
    [[nodiscard]] const std::vector<SpirvInstruction>& Instructions() const { return instructions; }
    [[nodiscard]] const std::vector<SpirvLoop>& EntryLoops() const { return loops; }
    [[nodiscard]] Effects InLoop(const SpirvLoop& loop) const;
    [[nodiscard]] bool WaitsForOthers(const SpirvLoop& loop) const;
    [[nodiscard]] bool FollowsMemory(const SpirvLoop& loop) const;
    [[nodiscard]] std::uint32_t FaultVariable() const { return faultVariable; }
    [[nodiscard]] std::vector<std::uint32_t> Before(std::uint32_t block) const;

private:
    struct Block {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::vector<std::uint32_t> after;
        std::vector<std::uint32_t> before;
    };

    void findLoops();
    [[nodiscard]] Effects effectsOf(std::size_t index) const;
    [[nodiscard]] std::uint32_t storageOf(std::uint32_t pointer) const;
    [[nodiscard]] bool ownRecord(std::uint32_t pointer) const;
    [[nodiscard]] bool dependsOn(std::uint32_t value, const SpirvLoop& loop, const std::unordered_set<std::uint32_t>& wanted, bool throughRead) const;

    std::vector<SpirvInstruction> instructions;
    std::vector<Effects> effects;
    std::vector<SpirvLoop> loops;
    std::vector<std::uint32_t> blockOf;
    std::unordered_map<std::uint32_t, Block> blocks;
    std::unordered_map<std::uint32_t, std::size_t> definitions;
    std::unordered_map<std::uint32_t, std::uint32_t> pointerStorage;
    std::unordered_map<std::uint32_t, Effects> functions;
    std::uint32_t entry = 0;
    std::uint32_t faultVariable = 0;
};

}

#endif
