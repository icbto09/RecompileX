#ifndef CORE_RECOMPILER_SRC_ELFIMAGE_HPP
#define CORE_RECOMPILER_SRC_ELFIMAGE_HPP

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rx {

struct ImageSymbol {
    std::string name;
    std::uint64_t address = 0;
    std::uint64_t size = 0;
};

struct ImageSegment {
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    bool executable = false;
};

class ElfImage {
public:
    static ElfImage Load(const std::filesystem::path& path);

    std::span<const std::uint8_t> Bytes(std::uint64_t address, std::uint64_t size) const;
    bool IsExecutable(std::uint64_t address) const;
    const std::vector<ImageSymbol>& Functions() const { return functions_; }
    const std::vector<ImageSegment>& Segments() const { return segments_; }
    std::optional<ImageSymbol> FunctionNamed(const std::string& name) const;

private:
    std::uint64_t base_ = 0;
    std::vector<std::uint8_t> memory_;
    std::vector<ImageSegment> segments_;
    std::vector<ImageSymbol> functions_;
};

}

#endif
