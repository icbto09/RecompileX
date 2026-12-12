#include "ElfImage.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace rx {
namespace {

constexpr std::uint16_t MachineX8664 = 62;
constexpr std::uint32_t ProgramLoad = 1;
constexpr std::uint32_t ProgramExecute = 1;
constexpr std::uint32_t SectionSymbols = 2;
constexpr std::uint32_t SectionDynamicSymbols = 11;
constexpr std::uint8_t SymbolFunction = 2;

struct FileHeader {
    unsigned char ident[16];
    std::uint16_t type;
    std::uint16_t machine;
    std::uint32_t version;
    std::uint64_t entry;
    std::uint64_t programHeaderOffset;
    std::uint64_t sectionHeaderOffset;
    std::uint32_t flags;
    std::uint16_t headerSize;
    std::uint16_t programHeaderSize;
    std::uint16_t programHeaderCount;
    std::uint16_t sectionHeaderSize;
    std::uint16_t sectionHeaderCount;
    std::uint16_t sectionNameIndex;
};

struct ProgramHeader {
    std::uint32_t type;
    std::uint32_t flags;
    std::uint64_t offset;
    std::uint64_t address;
    std::uint64_t physicalAddress;
    std::uint64_t fileSize;
    std::uint64_t memorySize;
    std::uint64_t alignment;
};

struct SectionHeader {
    std::uint32_t name;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint64_t address;
    std::uint64_t offset;
    std::uint64_t size;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t alignment;
    std::uint64_t entrySize;
};

struct Symbol {
    std::uint32_t name;
    unsigned char info;
    unsigned char other;
    std::uint16_t section;
    std::uint64_t value;
    std::uint64_t size;
};

template <typename T>
T Read(const std::vector<std::uint8_t>& file, std::uint64_t offset) {
    if (offset > file.size() || file.size() - offset < sizeof(T)) throw std::runtime_error("ELF structure lies outside the file");
    T value;
    std::memcpy(&value, file.data() + offset, sizeof(value));
    return value;
}

std::string ReadString(const std::vector<std::uint8_t>& file, std::uint64_t offset) {
    if (offset >= file.size()) throw std::runtime_error("ELF string lies outside the file");
    const auto* start = reinterpret_cast<const char*>(file.data() + offset);
    return std::string(start, strnlen(start, file.size() - offset));
}

}

ElfImage ElfImage::Load(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot open " + path.string());
    const std::vector<std::uint8_t> file{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    const auto header = Read<FileHeader>(file, 0);
    if (std::memcmp(header.ident, "\x7f" "ELF", 4) != 0 || header.ident[4] != 2 || header.ident[5] != 1) {
        throw std::runtime_error(path.string() + " is not a 64-bit little-endian ELF file");
    }
    if (header.machine != MachineX8664) throw std::runtime_error(path.string() + " is not x86-64 code");

    ElfImage image;
    std::uint64_t low = UINT64_MAX;
    std::uint64_t high = 0;
    std::vector<ProgramHeader> loads;
    for (std::uint16_t index = 0; index < header.programHeaderCount; ++index) {
        const auto program = Read<ProgramHeader>(file, header.programHeaderOffset + std::uint64_t{index} * header.programHeaderSize);
        if (program.type != ProgramLoad || program.memorySize == 0) continue;
        if (program.fileSize > program.memorySize || program.offset > file.size() || file.size() - program.offset < program.fileSize) {
            throw std::runtime_error("ELF segment lies outside the file");
        }
        loads.push_back(program);
        low = std::min(low, program.address);
        high = std::max(high, program.address + program.memorySize);
    }
    if (loads.empty()) throw std::runtime_error(path.string() + " has no loadable segments");
    image.base_ = low;
    image.memory_.assign(high - low, 0);
    for (const auto& program : loads) {
        std::memcpy(image.memory_.data() + (program.address - low), file.data() + program.offset, program.fileSize);
        image.segments_.push_back({program.address, program.memorySize, (program.flags & ProgramExecute) != 0});
    }

    std::vector<SectionHeader> sections;
    for (std::uint16_t index = 0; index < header.sectionHeaderCount; ++index) {
        sections.push_back(Read<SectionHeader>(file, header.sectionHeaderOffset + std::uint64_t{index} * header.sectionHeaderSize));
    }
    auto symbolTable = std::find_if(sections.begin(), sections.end(), [](const SectionHeader& section) { return section.type == SectionSymbols; });
    if (symbolTable == sections.end()) {
        symbolTable = std::find_if(sections.begin(), sections.end(), [](const SectionHeader& section) { return section.type == SectionDynamicSymbols; });
    }
    if (symbolTable != sections.end() && symbolTable->link < sections.size()) {
        const auto& strings = sections[symbolTable->link];
        for (std::uint64_t offset = 0; offset + sizeof(Symbol) <= symbolTable->size; offset += sizeof(Symbol)) {
            const auto symbol = Read<Symbol>(file, symbolTable->offset + offset);
            if ((symbol.info & 0xF) != SymbolFunction || symbol.section == 0 || symbol.size == 0) continue;
            if (!image.IsExecutable(symbol.value)) continue;
            image.functions_.push_back({ReadString(file, strings.offset + symbol.name), symbol.value, symbol.size});
        }
    }
    std::sort(image.functions_.begin(), image.functions_.end(), [](const ImageSymbol& left, const ImageSymbol& right) { return left.address < right.address; });
    image.functions_.erase(std::unique(image.functions_.begin(), image.functions_.end(),
        [](const ImageSymbol& left, const ImageSymbol& right) { return left.address == right.address; }), image.functions_.end());
    return image;
}

std::span<const std::uint8_t> ElfImage::Bytes(std::uint64_t address, std::uint64_t size) const {
    if (address < base_ || address - base_ > memory_.size()) return {};
    const std::uint64_t offset = address - base_;
    return {memory_.data() + offset, static_cast<std::size_t>(std::min<std::uint64_t>(size, memory_.size() - offset))};
}

bool ElfImage::IsExecutable(std::uint64_t address) const {
    return std::any_of(segments_.begin(), segments_.end(), [address](const ImageSegment& segment) {
        return segment.executable && address >= segment.address && address - segment.address < segment.size;
    });
}

std::optional<ImageSymbol> ElfImage::FunctionNamed(const std::string& name) const {
    const auto found = std::find_if(functions_.begin(), functions_.end(), [&name](const ImageSymbol& symbol) { return symbol.name == name; });
    if (found == functions_.end()) return std::nullopt;
    return *found;
}

}
