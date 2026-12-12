#include "Translator.hpp"

#include <Zydis/Zydis.h>

#include <algorithm>
#include <bit>
#include <format>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace rx {
namespace {

struct Decoded {
    std::uint64_t address = 0;
    ZydisDecodedInstruction instruction{};
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};

    std::uint64_t Next() const { return address + instruction.length; }
    const ZydisDecodedOperand& Op(unsigned index) const { return operands[index]; }
    unsigned Visible() const { return instruction.operand_count_visible; }
};

std::string Hex(std::uint64_t value) {
    return std::format("0x{:x}", value);
}

std::string Literal(std::uint64_t value) {
    return std::format("0x{:x}ull", value);
}

std::string Unsigned(unsigned bits) {
    switch (bits) {
    case 8: return "std::uint8_t";
    case 16: return "std::uint16_t";
    case 32: return "std::uint32_t";
    case 64: return "std::uint64_t";
    default: throw std::logic_error(std::format("no integer type of {} bits", bits));
    }
}

std::string Signed(unsigned bits) {
    switch (bits) {
    case 8: return "std::int8_t";
    case 16: return "std::int16_t";
    case 32: return "std::int32_t";
    case 64: return "std::int64_t";
    default: throw std::logic_error(std::format("no integer type of {} bits", bits));
    }
}

std::uint64_t Mask(unsigned bits) {
    return bits >= 64 ? ~0ull : (1ull << bits) - 1;
}

int GprIndex(ZydisRegister reg) {
    const ZydisRegister enclosing = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, reg);
    if (enclosing >= ZYDIS_REGISTER_RAX && enclosing <= ZYDIS_REGISTER_R15) return enclosing - ZYDIS_REGISTER_RAX;
    return -1;
}

bool IsHighByte(ZydisRegister reg) {
    return reg == ZYDIS_REGISTER_AH || reg == ZYDIS_REGISTER_CH || reg == ZYDIS_REGISTER_DH || reg == ZYDIS_REGISTER_BH;
}

int VectorIndex(ZydisRegister reg) {
    if (reg >= ZYDIS_REGISTER_XMM0 && reg <= ZYDIS_REGISTER_XMM15) return reg - ZYDIS_REGISTER_XMM0;
    return -1;
}

bool IsGpr(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && GprIndex(operand.reg.value) >= 0;
}

bool IsVector(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && VectorIndex(operand.reg.value) >= 0;
}

bool IsMemory(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.type != ZYDIS_MEMOP_TYPE_AGEN;
}

std::string Condition(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_JO: case ZYDIS_MNEMONIC_SETO: case ZYDIS_MNEMONIC_CMOVO: return "flags.of";
    case ZYDIS_MNEMONIC_JNO: case ZYDIS_MNEMONIC_SETNO: case ZYDIS_MNEMONIC_CMOVNO: return "!flags.of";
    case ZYDIS_MNEMONIC_JB: case ZYDIS_MNEMONIC_SETB: case ZYDIS_MNEMONIC_CMOVB: return "flags.cf";
    case ZYDIS_MNEMONIC_JNB: case ZYDIS_MNEMONIC_SETNB: case ZYDIS_MNEMONIC_CMOVNB: return "!flags.cf";
    case ZYDIS_MNEMONIC_JZ: case ZYDIS_MNEMONIC_SETZ: case ZYDIS_MNEMONIC_CMOVZ: return "flags.zf";
    case ZYDIS_MNEMONIC_JNZ: case ZYDIS_MNEMONIC_SETNZ: case ZYDIS_MNEMONIC_CMOVNZ: return "!flags.zf";
    case ZYDIS_MNEMONIC_JBE: case ZYDIS_MNEMONIC_SETBE: case ZYDIS_MNEMONIC_CMOVBE: return "(flags.cf || flags.zf)";
    case ZYDIS_MNEMONIC_JNBE: case ZYDIS_MNEMONIC_SETNBE: case ZYDIS_MNEMONIC_CMOVNBE: return "!(flags.cf || flags.zf)";
    case ZYDIS_MNEMONIC_JS: case ZYDIS_MNEMONIC_SETS: case ZYDIS_MNEMONIC_CMOVS: return "flags.sf";
    case ZYDIS_MNEMONIC_JNS: case ZYDIS_MNEMONIC_SETNS: case ZYDIS_MNEMONIC_CMOVNS: return "!flags.sf";
    case ZYDIS_MNEMONIC_JP: case ZYDIS_MNEMONIC_SETP: case ZYDIS_MNEMONIC_CMOVP: return "flags.pf";
    case ZYDIS_MNEMONIC_JNP: case ZYDIS_MNEMONIC_SETNP: case ZYDIS_MNEMONIC_CMOVNP: return "!flags.pf";
    case ZYDIS_MNEMONIC_JL: case ZYDIS_MNEMONIC_SETL: case ZYDIS_MNEMONIC_CMOVL: return "(flags.sf != flags.of)";
    case ZYDIS_MNEMONIC_JNL: case ZYDIS_MNEMONIC_SETNL: case ZYDIS_MNEMONIC_CMOVNL: return "(flags.sf == flags.of)";
    case ZYDIS_MNEMONIC_JLE: case ZYDIS_MNEMONIC_SETLE: case ZYDIS_MNEMONIC_CMOVLE: return "(flags.zf || flags.sf != flags.of)";
    case ZYDIS_MNEMONIC_JNLE: case ZYDIS_MNEMONIC_SETNLE: case ZYDIS_MNEMONIC_CMOVNLE: return "(!flags.zf && flags.sf == flags.of)";
    case ZYDIS_MNEMONIC_JRCXZ: return "(r1 == 0)";
    case ZYDIS_MNEMONIC_JECXZ: return "(static_cast<std::uint32_t>(r1) == 0)";
    default: return {};
    }
}

bool IsConditionalJump(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_JO: case ZYDIS_MNEMONIC_JNO: case ZYDIS_MNEMONIC_JB: case ZYDIS_MNEMONIC_JNB:
    case ZYDIS_MNEMONIC_JZ: case ZYDIS_MNEMONIC_JNZ: case ZYDIS_MNEMONIC_JBE: case ZYDIS_MNEMONIC_JNBE:
    case ZYDIS_MNEMONIC_JS: case ZYDIS_MNEMONIC_JNS: case ZYDIS_MNEMONIC_JP: case ZYDIS_MNEMONIC_JNP:
    case ZYDIS_MNEMONIC_JL: case ZYDIS_MNEMONIC_JNL: case ZYDIS_MNEMONIC_JLE: case ZYDIS_MNEMONIC_JNLE:
    case ZYDIS_MNEMONIC_JRCXZ: case ZYDIS_MNEMONIC_JECXZ:
        return true;
    default:
        return false;
    }
}

std::string FunctionName(std::uint64_t address) {
    return std::format("F_{:x}", address);
}

std::string LabelName(std::uint64_t address) {
    return std::format("L_{:x}", address);
}

class FunctionEmitter {
public:
    FunctionEmitter(const ElfImage& image, const std::set<std::uint64_t>& starts, const ImageSymbol& function, TranslationReport& report)
        : image_(image), starts_(starts), function_(function), report_(report) {}

    std::string Emit() {
        Decode();
        Analyze();
        out_ << "static void " << FunctionName(function_.address) << "(rx::GuestContext* ctx) {\n";
        for (int index = 0; index < 16; ++index) {
            if (usedGpr_ & (1u << index)) out_ << std::format("    std::uint64_t r{0} = ctx->gpr[{0}];\n", index);
            if (usedVector_ & (1u << index)) out_ << std::format("    rx::V128 v{0} = rx::ContextVector(ctx, {0});\n", index);
        }
        out_ << "    rx::Flags flags;\n";
        out_ << "    static_cast<void>(flags);\n";
        for (const auto& decoded : instructions_) {
            if (labels_.contains(decoded.address)) out_ << LabelName(decoded.address) << ":;\n";
            EmitInstruction(decoded);
        }
        const std::uint64_t end = instructions_.empty() ? function_.address : instructions_.back().Next();
        if (undecodable_ != 0) {
            ++report_.unsupported["(undecodable bytes)"];
            ++report_.unsupportedInstructions;
            Line(std::format("{}rx::Unimplemented(ctx, rx_module_base + {}, \"undecodable bytes\");", SyncOut(), Literal(undecodable_)));
        } else if (instructions_.empty() || !IsTerminator(instructions_.back())) {
            EmitTransfer(end, end);
        }
        out_ << "}\n\n";
        return out_.str();
    }

private:
    void Decode() {
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        const auto bytes = image_.Bytes(function_.address, function_.size);
        std::uint64_t offset = 0;
        while (offset < bytes.size()) {
            Decoded decoded;
            decoded.address = function_.address + offset;
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - offset, &decoded.instruction, decoded.operands))) {
                undecodable_ = decoded.address;
                break;
            }
            offset += decoded.instruction.length;
            instructions_.push_back(decoded);
        }
        report_.instructions += instructions_.size();
    }

    void Note(ZydisRegister reg, bool written) {
        if (const int index = GprIndex(reg); index >= 0) {
            usedGpr_ |= 1u << index;
            if (written) writtenGpr_ |= 1u << index;
        }
        if (const int index = VectorIndex(reg); index >= 0) {
            usedVector_ |= 1u << index;
            if (written) writtenVector_ |= 1u << index;
        }
    }

    void Analyze() {
        usedGpr_ = writtenGpr_ = 1u << 4;
        std::set<std::uint64_t> addresses;
        for (const auto& decoded : instructions_) addresses.insert(decoded.address);
        for (const auto& decoded : instructions_) {
            for (unsigned index = 0; index < decoded.instruction.operand_count; ++index) {
                const auto& operand = decoded.Op(index);
                if (operand.type == ZYDIS_OPERAND_TYPE_REGISTER) {
                    Note(operand.reg.value, (operand.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE) != 0);
                } else if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY) {
                    Note(operand.mem.base, false);
                    Note(operand.mem.index, false);
                }
            }
            const auto mnemonic = decoded.instruction.mnemonic;
            if ((IsConditionalJump(mnemonic) || mnemonic == ZYDIS_MNEMONIC_JMP) && decoded.Op(0).type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                std::uint64_t target = 0;
                ZydisCalcAbsoluteAddress(&decoded.instruction, &decoded.Op(0), decoded.address, &target);
                if (addresses.contains(target)) labels_.insert(target);
            }
            if (mnemonic == ZYDIS_MNEMONIC_JMP && decoded.Op(0).type != ZYDIS_OPERAND_TYPE_IMMEDIATE) indirectJump_ = true;
        }
        if (indirectJump_) labels_ = addresses;
        if (undecodable_) usedGpr_ = writtenGpr_ = 0xFFFF;
    }

    static bool IsTerminator(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        return mnemonic == ZYDIS_MNEMONIC_RET || mnemonic == ZYDIS_MNEMONIC_JMP || mnemonic == ZYDIS_MNEMONIC_UD2 ||
            mnemonic == ZYDIS_MNEMONIC_HLT || mnemonic == ZYDIS_MNEMONIC_INT3;
    }

    std::string SyncOut() const {
        std::string text;
        for (int index = 0; index < 16; ++index) {
            if (writtenGpr_ & (1u << index)) text += std::format("ctx->gpr[{0}] = r{0}; ", index);
            if (writtenVector_ & (1u << index)) text += std::format("rx::SetContextVector(ctx, {0}, v{0}); ", index);
        }
        return text;
    }

    std::string SyncIn() const {
        std::string text;
        for (int index = 0; index < 16; ++index) {
            if ((usedGpr_ & CallerSavedGpr & (1u << index)) != 0) text += std::format("r{0} = ctx->gpr[{0}]; ", index);
            if ((usedVector_ & ReturnVectors & (1u << index)) != 0) text += std::format("v{0} = rx::ContextVector(ctx, {0}); ", index);
        }
        return text;
    }

    static constexpr std::uint32_t CallerSavedGpr = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 4) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) |
        (1u << 10) | (1u << 11);
    static constexpr std::uint32_t ReturnVectors = (1u << 0) | (1u << 1);

    std::string Address(const Decoded& decoded) const {
        return "rx_module_base + " + Literal(decoded.address);
    }

    void Line(const std::string& text) {
        out_ << "    " << text << "\n";
    }

    void Unsupported(const Decoded& decoded, std::string_view reason = {}) {
        char text[96];
        ZydisFormatter formatter;
        ZydisFormatterInit(&formatter, ZYDIS_FORMATTER_STYLE_INTEL);
        ZydisFormatterFormatInstruction(&formatter, &decoded.instruction, decoded.operands, decoded.instruction.operand_count_visible,
            text, sizeof(text), decoded.address, nullptr);
        std::string key = ZydisMnemonicGetString(decoded.instruction.mnemonic);
        if (!reason.empty()) key += std::string(" (") + std::string(reason) + ")";
        ++report_.unsupported[key];
        ++report_.unsupportedInstructions;
        std::string escaped;
        for (const char character : std::string_view(text)) {
            if (character == '"' || character == '\\') escaped += '\\';
            escaped += character;
        }
        Line(std::format("{}rx::Unimplemented(ctx, {}, \"{}\");", SyncOut(), Address(decoded), escaped));
    }

    std::string ReadGpr(ZydisRegister reg) const {
        const int index = GprIndex(reg);
        const unsigned bits = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, reg);
        if (IsHighByte(reg)) return std::format("static_cast<std::uint8_t>(r{} >> 8)", index);
        if (bits == 64) return std::format("r{}", index);
        return std::format("static_cast<{}>(r{})", Unsigned(bits), index);
    }

    std::string WriteGpr(ZydisRegister reg, const std::string& value) const {
        const int index = GprIndex(reg);
        const unsigned bits = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, reg);
        if (IsHighByte(reg)) {
            return std::format("r{0} = (r{0} & ~0xFF00ull) | (static_cast<std::uint64_t>(static_cast<std::uint8_t>({1})) << 8);", index, value);
        }
        switch (bits) {
        case 64: return std::format("r{} = static_cast<std::uint64_t>({});", index, value);
        case 32: return std::format("r{} = static_cast<std::uint32_t>({});", index, value);
        case 16: return std::format("r{0} = (r{0} & ~0xFFFFull) | static_cast<std::uint16_t>({1});", index, value);
        case 8: return std::format("r{0} = (r{0} & ~0xFFull) | static_cast<std::uint8_t>({1});", index, value);
        default: throw std::logic_error("unexpected register width");
        }
    }

    std::string EffectiveAddress(const Decoded& decoded, const ZydisDecodedOperand& operand) const {
        const auto& memory = operand.mem;
        std::string address;
        if (memory.base == ZYDIS_REGISTER_RIP) {
            address = "rx_module_base + " + Literal(decoded.Next());
        } else if (memory.base != ZYDIS_REGISTER_NONE) {
            address = std::format("static_cast<std::uint64_t>({})", ReadGpr(memory.base));
        }
        if (memory.index != ZYDIS_REGISTER_NONE) {
            const std::string index = std::format("static_cast<std::uint64_t>({})", ReadGpr(memory.index));
            const std::string scaled = memory.scale > 1 ? std::format("{} * {}", index, memory.scale) : index;
            address = address.empty() ? scaled : address + " + " + scaled;
        }
        if (memory.disp.has_displacement && memory.disp.value != 0) {
            const std::string displacement = Literal(static_cast<std::uint64_t>(memory.disp.value));
            address = address.empty() ? displacement : address + " + " + displacement;
        }
        if (address.empty()) address = "0ull";
        if (decoded.instruction.address_width == 32) address = std::format("static_cast<std::uint32_t>({})", address);
        if (memory.segment == ZYDIS_REGISTER_FS) address = std::format("ctx->fsBase + ({})", address);
        if (memory.segment == ZYDIS_REGISTER_GS) address = std::format("ctx->gsBase + ({})", address);
        return address;
    }

    std::string Immediate(const ZydisDecodedOperand& operand, unsigned bits) const {
        const std::uint64_t value = operand.imm.is_signed ? static_cast<std::uint64_t>(operand.imm.value.s) : operand.imm.value.u;
        return std::format("static_cast<{}>({})", Unsigned(bits), Literal(value & Mask(bits)));
    }

    std::string Read(const ZydisDecodedOperand& operand, unsigned bits) const {
        switch (operand.type) {
        case ZYDIS_OPERAND_TYPE_REGISTER:
            return std::format("static_cast<{}>({})", Unsigned(bits), ReadGpr(operand.reg.value));
        case ZYDIS_OPERAND_TYPE_MEMORY:
            return std::format("rx::Load<{}>(ea)", Unsigned(bits));
        case ZYDIS_OPERAND_TYPE_IMMEDIATE:
            return Immediate(operand, bits);
        default:
            throw std::logic_error("unreadable operand");
        }
    }

    std::string Write(const ZydisDecodedOperand& operand, unsigned bits, const std::string& value) const {
        switch (operand.type) {
        case ZYDIS_OPERAND_TYPE_REGISTER:
            return WriteGpr(operand.reg.value, value);
        case ZYDIS_OPERAND_TYPE_MEMORY:
            return std::format("rx::Store<{}>(ea, static_cast<{}>({}));", Unsigned(bits), Unsigned(bits), value);
        default:
            throw std::logic_error("unwritable operand");
        }
    }

    bool SupportedOperands(const Decoded& decoded) const {
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            const auto& operand = decoded.Op(index);
            if (operand.type == ZYDIS_OPERAND_TYPE_REGISTER && !IsGpr(operand) && !IsVector(operand)) return false;
            if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.segment != ZYDIS_REGISTER_DS && operand.mem.segment != ZYDIS_REGISTER_SS &&
                operand.mem.segment != ZYDIS_REGISTER_ES && operand.mem.segment != ZYDIS_REGISTER_CS && operand.mem.segment != ZYDIS_REGISTER_FS &&
                operand.mem.segment != ZYDIS_REGISTER_GS && operand.mem.segment != ZYDIS_REGISTER_NONE) {
                return false;
            }
        }
        return true;
    }

    void EmitTransfer(std::uint64_t source, std::uint64_t target) {
        if (labels_.contains(target)) {
            Line("goto " + LabelName(target) + ";");
        } else if (starts_.contains(target)) {
            Line(std::format("{}{}(ctx); return;", SyncOut(), FunctionName(target)));
        } else {
            Line(std::format("{}rx::Dispatch(ctx, rx_module_base + {}, rx_module_base + {}); return;", SyncOut(), Literal(source), Literal(target)));
        }
    }

    void EmitCall(const Decoded& decoded) {
        const auto& operand = decoded.Op(0);
        const std::string returnAddress = "rx_module_base + " + Literal(decoded.Next());
        if (operand.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            std::uint64_t target = 0;
            ZydisCalcAbsoluteAddress(&decoded.instruction, &operand, decoded.address, &target);
            Line(std::format("r4 -= 8; rx::Store<std::uint64_t>(r4, {});", returnAddress));
            if (starts_.contains(target)) {
                Line(std::format("{}{}(ctx); {}", SyncOut(), FunctionName(target), SyncIn()));
            } else {
                Line(std::format("{}rx::Dispatch(ctx, {}, rx_module_base + {}); {}", SyncOut(), Address(decoded), Literal(target), SyncIn()));
            }
            return;
        }
        Line(std::format("const std::uint64_t target = {};", Read(operand, 64)));
        Line(std::format("r4 -= 8; rx::Store<std::uint64_t>(r4, {});", returnAddress));
        Line(std::format("{}rx::Dispatch(ctx, {}, target); {}", SyncOut(), Address(decoded), SyncIn()));
    }

    void EmitJump(const Decoded& decoded) {
        const auto& operand = decoded.Op(0);
        if (operand.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            std::uint64_t target = 0;
            ZydisCalcAbsoluteAddress(&decoded.instruction, &operand, decoded.address, &target);
            EmitTransfer(decoded.address, target);
            return;
        }
        Line(std::format("const std::uint64_t target = {};", Read(operand, 64)));
        Line("switch (target - rx_module_base) {");
        for (const std::uint64_t label : labels_) Line(std::format("case {}: goto {};", Literal(label), LabelName(label)));
        Line(std::format("default: {}rx::Dispatch(ctx, {}, target); return;", SyncOut(), Address(decoded)));
        Line("}");
    }

    void EmitVectorMove(const Decoded& decoded) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        if (IsVector(destination) && IsVector(source)) {
            Line(std::format("v{} = v{};", VectorIndex(destination.reg.value), VectorIndex(source.reg.value)));
        } else if (IsVector(destination) && IsMemory(source)) {
            Line(std::format("v{} = rx::LoadVector(ea);", VectorIndex(destination.reg.value)));
        } else if (IsMemory(destination) && IsVector(source)) {
            Line(std::format("rx::StoreVector(ea, v{});", VectorIndex(source.reg.value)));
        } else {
            Unsupported(decoded, "operands");
        }
    }

    void EmitScalarMove(const Decoded& decoded) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        const unsigned bits = decoded.instruction.mnemonic == ZYDIS_MNEMONIC_MOVD ? 32 : 64;
        if (IsVector(destination) && IsVector(source)) {
            Line(std::format("v{} = rx::V128{{v{}.lo, 0}};", VectorIndex(destination.reg.value), VectorIndex(source.reg.value)));
        } else if (IsVector(destination)) {
            Line(std::format("v{} = rx::V128{{static_cast<std::uint64_t>({}), 0}};", VectorIndex(destination.reg.value), Read(source, bits)));
        } else if (IsVector(source)) {
            Line(Write(destination, bits, std::format("static_cast<{}>(v{}.lo)", Unsigned(bits), VectorIndex(source.reg.value))));
        } else {
            Unsupported(decoded, "operands");
        }
    }

    void EmitVectorLogic(const Decoded& decoded, std::string_view operation, bool invertDestination) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        if (!IsVector(destination) || !(IsVector(source) || IsMemory(source))) {
            Unsupported(decoded, "operands");
            return;
        }
        const int target = VectorIndex(destination.reg.value);
        const std::string value = IsVector(source) ? std::format("v{}", VectorIndex(source.reg.value)) : "rx::LoadVector(ea)";
        Line(std::format("{{ const rx::V128 source = {}; v{} = rx::V128{{{}v{}.lo {} source.lo, {}v{}.hi {} source.hi}}; }}", value, target,
            invertDestination ? "~" : "", target, operation, invertDestination ? "~" : "", target, operation));
    }

    void EmitBinary(const Decoded& decoded, std::string_view helper, bool store) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        const std::string type = Unsigned(bits);
        const std::string value = std::format("rx::{}<{}>(flags, {}, {})", helper, type, Read(destination, bits), Read(decoded.Op(1), bits));
        if (store) Line(Write(destination, bits, value));
        else Line(value + ";");
    }

    void EmitLogic(const Decoded& decoded, std::string_view operation, bool store) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        const std::string type = Unsigned(bits);
        if (decoded.instruction.mnemonic == ZYDIS_MNEMONIC_XOR && IsGpr(destination) && IsGpr(decoded.Op(1)) &&
            destination.reg.value == decoded.Op(1).reg.value) {
            Line(Write(destination, bits, std::format("rx::Logic<{}>(flags, 0)", type)));
            return;
        }
        const std::string value = std::format("rx::Logic<{0}>(flags, static_cast<{0}>({1} {2} {3}))", type, Read(destination, bits), operation,
            Read(decoded.Op(1), bits));
        if (store) Line(Write(destination, bits, value));
        else Line(value + ";");
    }

    void EmitUnary(const Decoded& decoded, std::string_view helper) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        Line(Write(destination, bits, std::format("rx::{}<{}>(flags, {})", helper, Unsigned(bits), Read(destination, bits))));
    }

    void EmitShift(const Decoded& decoded, std::string_view helper) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        std::string count = "static_cast<std::uint8_t>(1)";
        if (decoded.Visible() > 1) count = Read(decoded.Op(1), 8);
        Line(Write(destination, bits, std::format("rx::{}<{}>(flags, {}, {})", helper, Unsigned(bits), Read(destination, bits), count)));
    }

    void EmitMultiply(const Decoded& decoded, bool isSigned) {
        const unsigned bits = decoded.Op(0).size;
        const std::string type = Unsigned(bits);
        const std::string helper = isSigned ? "Imul" : "Mul";
        if (bits == 8) {
            Line(std::format("{{ const auto product = rx::{}<std::uint8_t>(flags, static_cast<std::uint8_t>(r0), {}); "
                             "r0 = (r0 & ~0xFFFFull) | (static_cast<std::uint64_t>(product.high) << 8) | product.low; }}",
                helper, Read(decoded.Op(0), 8)));
            return;
        }
        Line(std::format("{{ const auto product = rx::{}<{}>(flags, static_cast<{}>(r0), {}); {} {} }}", helper, type, type, Read(decoded.Op(0), bits),
            WriteGpr(RegisterOf(0, bits), "product.low"), WriteGpr(RegisterOf(2, bits), "product.high")));
    }

    void EmitDivide(const Decoded& decoded, bool isSigned) {
        const unsigned bits = decoded.Op(0).size;
        const std::string type = Unsigned(bits);
        const std::string helper = isSigned ? "Idiv" : "Div";
        if (bits == 8) {
            Line(std::format("{{ const auto result = rx::{}<std::uint8_t>(ctx, {}, static_cast<std::uint8_t>(r0 >> 8), static_cast<std::uint8_t>(r0), {}); "
                             "r0 = (r0 & ~0xFFFFull) | (static_cast<std::uint64_t>(result.high) << 8) | result.low; }}",
                helper, Address(decoded), Read(decoded.Op(0), 8)));
            return;
        }
        Line(std::format("{{ const auto result = rx::{}<{}>(ctx, {}, static_cast<{}>(r2), static_cast<{}>(r0), {}); {} {} }}", helper, type, Address(decoded),
            type, type, Read(decoded.Op(0), bits), WriteGpr(RegisterOf(0, bits), "result.low"), WriteGpr(RegisterOf(2, bits), "result.high")));
    }

    static ZydisRegister RegisterOf(int index, unsigned bits) {
        switch (bits) {
        case 16: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR16, static_cast<ZyanU8>(index));
        case 32: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR32, static_cast<ZyanU8>(index));
        case 64: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR64, static_cast<ZyanU8>(index));
        default: throw std::logic_error("unexpected register width");
        }
    }

    void EmitInstruction(const Decoded& decoded) {
        const auto& instruction = decoded.instruction;
        if (!SupportedOperands(decoded)) {
            Unsupported(decoded, "operands");
            return;
        }
        if ((instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) != 0) {
            Unsupported(decoded, "lock");
            return;
        }
        if (instruction.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY) {
            Unsupported(decoded, "vex");
            return;
        }
        out_ << "    {\n";
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            if (IsMemory(decoded.Op(index))) {
                Line(std::format("const std::uint64_t ea = {};", EffectiveAddress(decoded, decoded.Op(index))));
                Line("static_cast<void>(ea);");
                break;
            }
        }
        EmitBody(decoded);
        out_ << "    }\n";
    }

    void EmitBody(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const unsigned width = op0.size;
        if (const std::string condition = Condition(mnemonic); !condition.empty()) {
            if (IsConditionalJump(mnemonic)) {
                std::uint64_t target = 0;
                ZydisCalcAbsoluteAddress(&decoded.instruction, &op0, decoded.address, &target);
                Line("if (" + condition + ") {");
                EmitTransfer(decoded.address, target);
                Line("}");
            } else if (mnemonic >= ZYDIS_MNEMONIC_SETB && mnemonic <= ZYDIS_MNEMONIC_SETZ) {
                Line(Write(op0, 8, std::format("static_cast<std::uint8_t>({} ? 1 : 0)", condition)));
            } else {
                Line(Write(op0, width, std::format("{} ? {} : {}", condition, Read(decoded.Op(1), width), Read(op0, width))));
            }
            return;
        }
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_NOP:
        case ZYDIS_MNEMONIC_ENDBR64:
        case ZYDIS_MNEMONIC_PAUSE:
        case ZYDIS_MNEMONIC_PREFETCHT0:
        case ZYDIS_MNEMONIC_PREFETCHT1:
        case ZYDIS_MNEMONIC_PREFETCHT2:
        case ZYDIS_MNEMONIC_PREFETCHNTA:
            return;
        case ZYDIS_MNEMONIC_MOV:
            if (IsGpr(op0) || IsMemory(op0)) Line(Write(op0, width, Read(decoded.Op(1), width)));
            else Unsupported(decoded, "operands");
            return;
        case ZYDIS_MNEMONIC_MOVZX:
            Line(Write(op0, width, Read(decoded.Op(1), decoded.Op(1).size)));
            return;
        case ZYDIS_MNEMONIC_MOVSX:
        case ZYDIS_MNEMONIC_MOVSXD: {
            const unsigned sourceBits = decoded.Op(1).size;
            Line(Write(op0, width, std::format("static_cast<{}>(static_cast<{}>(static_cast<{}>({})))", Unsigned(width), Signed(width),
                Signed(sourceBits), Read(decoded.Op(1), sourceBits))));
            return;
        }
        case ZYDIS_MNEMONIC_LEA:
            Line(WriteGpr(op0.reg.value, EffectiveAddress(decoded, decoded.Op(1))));
            return;
        case ZYDIS_MNEMONIC_ADD: EmitBinary(decoded, "Add", true); return;
        case ZYDIS_MNEMONIC_ADC: EmitBinary(decoded, "Adc", true); return;
        case ZYDIS_MNEMONIC_SUB: EmitBinary(decoded, "Sub", true); return;
        case ZYDIS_MNEMONIC_SBB: EmitBinary(decoded, "Sbb", true); return;
        case ZYDIS_MNEMONIC_CMP: EmitBinary(decoded, "Sub", false); return;
        case ZYDIS_MNEMONIC_AND: EmitLogic(decoded, "&", true); return;
        case ZYDIS_MNEMONIC_OR: EmitLogic(decoded, "|", true); return;
        case ZYDIS_MNEMONIC_XOR: EmitLogic(decoded, "^", true); return;
        case ZYDIS_MNEMONIC_TEST: EmitLogic(decoded, "&", false); return;
        case ZYDIS_MNEMONIC_NOT:
            Line(Write(op0, width, std::format("static_cast<{}>(~{})", Unsigned(width), Read(op0, width))));
            return;
        case ZYDIS_MNEMONIC_NEG: EmitUnary(decoded, "Neg"); return;
        case ZYDIS_MNEMONIC_INC: EmitUnary(decoded, "Inc"); return;
        case ZYDIS_MNEMONIC_DEC: EmitUnary(decoded, "Dec"); return;
        case ZYDIS_MNEMONIC_SHL: EmitShift(decoded, "Shl"); return;
        case ZYDIS_MNEMONIC_SHR: EmitShift(decoded, "Shr"); return;
        case ZYDIS_MNEMONIC_SAR: EmitShift(decoded, "Sar"); return;
        case ZYDIS_MNEMONIC_ROL: EmitShift(decoded, "Rol"); return;
        case ZYDIS_MNEMONIC_ROR: EmitShift(decoded, "Ror"); return;
        case ZYDIS_MNEMONIC_IMUL:
            if (decoded.Visible() == 1) {
                EmitMultiply(decoded, true);
            } else {
                const auto& left = decoded.Visible() == 3 ? decoded.Op(1) : op0;
                const auto& right = decoded.Visible() == 3 ? decoded.Op(2) : decoded.Op(1);
                Line(Write(op0, width, std::format("rx::ImulTruncate<{}>(flags, {}, {})", Unsigned(width), Read(left, width), Read(right, width))));
            }
            return;
        case ZYDIS_MNEMONIC_MUL: EmitMultiply(decoded, false); return;
        case ZYDIS_MNEMONIC_DIV: EmitDivide(decoded, false); return;
        case ZYDIS_MNEMONIC_IDIV: EmitDivide(decoded, true); return;
        case ZYDIS_MNEMONIC_PUSH:
            if (width != 64) {
                Unsupported(decoded, "width");
                return;
            }
            Line(std::format("{{ const std::uint64_t value = {}; r4 -= 8; rx::Store<std::uint64_t>(r4, value); }}", Read(op0, 64)));
            return;
        case ZYDIS_MNEMONIC_POP:
            if (width != 64) {
                Unsupported(decoded, "width");
                return;
            }
            Line(std::format("{{ const std::uint64_t value = rx::Load<std::uint64_t>(r4); r4 += 8; {} }}", Write(op0, 64, "value")));
            return;
        case ZYDIS_MNEMONIC_LEAVE:
            Line("r4 = r5; r5 = rx::Load<std::uint64_t>(r4); r4 += 8;");
            return;
        case ZYDIS_MNEMONIC_CALL: EmitCall(decoded); return;
        case ZYDIS_MNEMONIC_JMP: EmitJump(decoded); return;
        case ZYDIS_MNEMONIC_RET: {
            const std::uint64_t extra = decoded.Visible() > 0 ? op0.imm.value.u : 0;
            Line(std::format("r4 += {}; {}return;", 8 + extra, SyncOut()));
            return;
        }
        case ZYDIS_MNEMONIC_XCHG: {
            const auto& op1 = decoded.Op(1);
            if (IsMemory(op0) || IsMemory(op1)) {
                const auto& reg = IsMemory(op0) ? op1 : op0;
                Line(std::format("{{ const {0} old = __atomic_exchange_n(reinterpret_cast<{0}*>(ea), {1}, __ATOMIC_SEQ_CST); {2} }}", Unsigned(width),
                    Read(reg, width), Write(reg, width, "old")));
            } else {
                Line(std::format("{{ const {} left = {}; {} {} }}", Unsigned(width), Read(op0, width), Write(op0, width, Read(op1, width)),
                    Write(op1, width, "left")));
            }
            return;
        }
        case ZYDIS_MNEMONIC_BSWAP:
            Line(Write(op0, width, std::format("__builtin_bswap{}({})", width, Read(op0, width))));
            return;
        case ZYDIS_MNEMONIC_CBW: Line("r0 = (r0 & ~0xFFFFull) | static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<std::int8_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CWDE: Line("r0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CDQE: Line("r0 = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CWD: Line("r2 = (r2 & ~0xFFFFull) | ((r0 & 0x8000) ? 0xFFFFull : 0);"); return;
        case ZYDIS_MNEMONIC_CDQ: Line("r2 = (r0 & 0x80000000ull) ? 0xFFFFFFFFull : 0;"); return;
        case ZYDIS_MNEMONIC_CQO: Line("r2 = (r0 >> 63) ? ~0ull : 0;"); return;
        case ZYDIS_MNEMONIC_BT:
            if (IsMemory(op0) && decoded.Op(1).type == ZYDIS_OPERAND_TYPE_REGISTER) {
                Unsupported(decoded, "memory bit string");
                return;
            }
            Line(std::format("flags.cf = (({} >> ({} & {})) & 1) != 0;", Read(op0, width), Read(decoded.Op(1), width), width - 1));
            return;
        case ZYDIS_MNEMONIC_BSF:
        case ZYDIS_MNEMONIC_BSR: {
            const std::string builtin = mnemonic == ZYDIS_MNEMONIC_BSF ? std::format("__builtin_ctzll(source)")
                                                                     : std::format("{} - __builtin_clzll(source)", 63);
            Line(std::format("{{ const std::uint64_t source = {}; flags.zf = source == 0; if (source != 0) {{ {} }} }}", Read(decoded.Op(1), width),
                Write(op0, width, builtin)));
            return;
        }
        case ZYDIS_MNEMONIC_TZCNT:
            Line(std::format("{{ const {0} source = {1}; const {0} result = source == 0 ? {2} : static_cast<{0}>(__builtin_ctzll(source)); "
                             "flags.cf = source == 0; flags.zf = result == 0; {3} }}",
                Unsigned(width), Read(decoded.Op(1), width), width, Write(op0, width, "result")));
            return;
        case ZYDIS_MNEMONIC_LZCNT:
            Line(std::format("{{ const {0} source = {1}; const {0} result = source == 0 ? {2} : static_cast<{0}>(__builtin_clzll(source) - {3}); "
                             "flags.cf = source == 0; flags.zf = result == 0; {4} }}",
                Unsigned(width), Read(decoded.Op(1), width), width, 64 - width, Write(op0, width, "result")));
            return;
        case ZYDIS_MNEMONIC_POPCNT:
            Line(std::format("{{ const {0} source = {1}; flags = rx::Flags{{}}; flags.zf = source == 0; {2} }}", Unsigned(width), Read(decoded.Op(1), width),
                Write(op0, width, "__builtin_popcountll(source)")));
            return;
        case ZYDIS_MNEMONIC_MOVAPS:
        case ZYDIS_MNEMONIC_MOVUPS:
        case ZYDIS_MNEMONIC_MOVAPD:
        case ZYDIS_MNEMONIC_MOVUPD:
        case ZYDIS_MNEMONIC_MOVDQA:
        case ZYDIS_MNEMONIC_MOVDQU:
            EmitVectorMove(decoded);
            return;
        case ZYDIS_MNEMONIC_MOVD:
        case ZYDIS_MNEMONIC_MOVQ:
            EmitScalarMove(decoded);
            return;
        case ZYDIS_MNEMONIC_PXOR: case ZYDIS_MNEMONIC_XORPS: case ZYDIS_MNEMONIC_XORPD: EmitVectorLogic(decoded, "^", false); return;
        case ZYDIS_MNEMONIC_PAND: case ZYDIS_MNEMONIC_ANDPS: case ZYDIS_MNEMONIC_ANDPD: EmitVectorLogic(decoded, "&", false); return;
        case ZYDIS_MNEMONIC_POR: case ZYDIS_MNEMONIC_ORPS: case ZYDIS_MNEMONIC_ORPD: EmitVectorLogic(decoded, "|", false); return;
        case ZYDIS_MNEMONIC_PANDN: case ZYDIS_MNEMONIC_ANDNPS: case ZYDIS_MNEMONIC_ANDNPD: EmitVectorLogic(decoded, "&", true); return;
        case ZYDIS_MNEMONIC_UD2:
        case ZYDIS_MNEMONIC_INT3:
        case ZYDIS_MNEMONIC_HLT:
            Unsupported(decoded, "trap");
            return;
        default:
            Unsupported(decoded);
            return;
        }
    }

    const ElfImage& image_;
    const std::set<std::uint64_t>& starts_;
    const ImageSymbol& function_;
    TranslationReport& report_;
    std::vector<Decoded> instructions_;
    std::set<std::uint64_t> labels_;
    std::uint32_t usedGpr_ = 0;
    std::uint32_t writtenGpr_ = 0;
    std::uint32_t usedVector_ = 0;
    std::uint32_t writtenVector_ = 0;
    bool indirectJump_ = false;
    std::uint64_t undecodable_ = 0;
    std::ostringstream out_;
};

}

TranslationOutput Translate(const ElfImage& image, const std::vector<ImageSymbol>& functions) {
    TranslationOutput output;
    std::set<std::uint64_t> starts;
    for (const auto& function : functions) starts.insert(function.address);
    std::ostringstream source;
    source << "#include \"rx/Arithmetic.hpp\"\n\n";
    source << "extern \"C\" std::uint64_t rx_module_base = 0;\n\n";
    for (const auto& function : functions) source << "static void " << FunctionName(function.address) << "(rx::GuestContext* ctx);\n";
    source << "\n";
    for (const auto& function : functions) {
        FunctionEmitter emitter(image, starts, function, output.report);
        source << emitter.Emit();
        ++output.report.functions;
    }
    source << "static const rx::FunctionEntry rx_functions[] = {\n";
    for (const auto& function : functions) source << "    {" << Literal(function.address) << ", " << FunctionName(function.address) << "},\n";
    source << "};\n\n";
    source << "extern \"C\" rx::GuestFunction rx_lookup(std::uint64_t address) {\n";
    source << "    const std::uint64_t offset = address - rx_module_base;\n";
    source << "    std::size_t low = 0;\n";
    source << "    std::size_t high = sizeof(rx_functions) / sizeof(rx_functions[0]);\n";
    source << "    while (low < high) {\n";
    source << "        const std::size_t middle = (low + high) / 2;\n";
    source << "        if (rx_functions[middle].address < offset) low = middle + 1;\n";
    source << "        else high = middle;\n";
    source << "    }\n";
    source << "    if (low < sizeof(rx_functions) / sizeof(rx_functions[0]) && rx_functions[low].address == offset) return rx_functions[low].function;\n";
    source << "    return nullptr;\n";
    source << "}\n";
    output.source = source.str();
    return output;
}

}
