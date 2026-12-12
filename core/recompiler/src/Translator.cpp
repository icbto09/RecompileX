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
        case ZYDIS_MNEMONIC_BTS:
        case ZYDIS_MNEMONIC_BTR:
        case ZYDIS_MNEMONIC_BTC: {
            if (IsMemory(op0) && decoded.Op(1).type == ZYDIS_OPERAND_TYPE_REGISTER) {
                Unsupported(decoded, "memory bit string");
                return;
            }
            const std::string update = mnemonic == ZYDIS_MNEMONIC_BTS ? "value | mask" : mnemonic == ZYDIS_MNEMONIC_BTR ? "value & ~mask" : "value ^ mask";
            Line(std::format("{{ const {0} value = {1}; const {0} mask = static_cast<{0}>({0}{{1}} << ({2} & {3})); flags.cf = (value & mask) != 0; {4} }}",
                Unsigned(width), Read(op0, width), Read(decoded.Op(1), width), width - 1, Write(op0, width, std::format("static_cast<{}>({})", Unsigned(width), update))));
            return;
        }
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
            if (!EmitVector(decoded)) Unsupported(decoded);
            return;
        }
    }

    std::string VectorSource(const Decoded& decoded, unsigned index) const {
        const auto& operand = decoded.Op(index);
        if (IsVector(operand)) return std::format("v{}", VectorIndex(operand.reg.value));
        if (IsMemory(operand)) {
            if (operand.size >= 128) return "rx::LoadVector(ea)";
            return std::format("rx::Low<{0}>(rx::Load<{0}>(ea))", Unsigned(operand.size));
        }
        if (IsGpr(operand)) return std::format("rx::Low<{0}>({1})", Unsigned(operand.size), Read(operand, operand.size));
        throw std::logic_error("unexpected vector source");
    }

    static unsigned ImmediateOf(const Decoded& decoded, unsigned index) {
        return static_cast<unsigned>(decoded.Op(index).imm.value.u & 0xFF);
    }

    bool EmitVector(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const bool vectorDestination = IsVector(op0);
        const int d = vectorDestination ? VectorIndex(op0.reg.value) : -1;
        const auto source = [&](unsigned index) { return VectorSource(decoded, index); };
        const auto assign = [&](const std::string& value) { Line(std::format("v{} = {};", d, value)); };
        const auto binary = [&](std::string_view lane, std::string_view expression) {
            assign(std::format("rx::Map<{0}>(v{1}, {2}, []({0} a, {0} b) {{ return {3}; }})", lane, d, source(1), expression));
        };
        const auto scalar = [&](std::string_view lane, std::string_view expression) {
            assign(std::format("rx::MapLow<{0}>(v{1}, {2}, []({0} a, {0} b) {{ return {3}; }})", lane, d, source(1), expression));
        };
        const auto unary = [&](std::string_view lane, std::string_view expression) {
            assign(std::format("rx::MapUnary<{0}>({1}, []({0} b) {{ return {2}; }})", lane, source(1), expression));
        };
        const auto convert = [&](std::string_view from, std::string_view to, int count, std::string_view expression) {
            assign(std::format("rx::ConvertLanes<{0}, {1}, {2}>({3}, []({0} b) {{ return {4}; }})", from, to, count, source(1), expression));
        };
        const auto shift = [&](std::string_view helper, std::string_view lane) {
            const auto& count = decoded.Op(1);
            const std::string amount = count.type == ZYDIS_OPERAND_TYPE_IMMEDIATE ? std::to_string(ImmediateOf(decoded, 1)) : source(1) + ".lo";
            assign(std::format("rx::{}<{}>(v{}, {})", helper, lane, d, amount));
        };
        if (!vectorDestination) {
            switch (mnemonic) {
            case ZYDIS_MNEMONIC_MOVSS:
            case ZYDIS_MNEMONIC_MOVSD:
                if (!IsMemory(op0) || !IsVector(decoded.Op(1))) return false;
                Line(std::format("rx::Store<{0}>(ea, rx::Lane<{0}>(v{1}, 0));", mnemonic == ZYDIS_MNEMONIC_MOVSS ? "std::uint32_t" : "std::uint64_t",
                    VectorIndex(decoded.Op(1).reg.value)));
                return true;
            case ZYDIS_MNEMONIC_MOVHPS:
            case ZYDIS_MNEMONIC_MOVHPD:
                Line(std::format("rx::Store<std::uint64_t>(ea, v{}.hi);", VectorIndex(decoded.Op(1).reg.value)));
                return true;
            case ZYDIS_MNEMONIC_MOVLPS:
            case ZYDIS_MNEMONIC_MOVLPD:
                Line(std::format("rx::Store<std::uint64_t>(ea, v{}.lo);", VectorIndex(decoded.Op(1).reg.value)));
                return true;
            case ZYDIS_MNEMONIC_MOVNTPS:
            case ZYDIS_MNEMONIC_MOVNTPD:
            case ZYDIS_MNEMONIC_MOVNTDQ:
                Line(std::format("rx::StoreVector(ea, v{});", VectorIndex(decoded.Op(1).reg.value)));
                return true;
            case ZYDIS_MNEMONIC_MOVNTI:
                Line(Write(op0, op0.size, Read(decoded.Op(1), op0.size)));
                return true;
            case ZYDIS_MNEMONIC_CVTTSS2SI:
            case ZYDIS_MNEMONIC_CVTTSD2SI:
            case ZYDIS_MNEMONIC_CVTSS2SI:
            case ZYDIS_MNEMONIC_CVTSD2SI: {
                const bool truncate = mnemonic == ZYDIS_MNEMONIC_CVTTSS2SI || mnemonic == ZYDIS_MNEMONIC_CVTTSD2SI;
                const bool single = mnemonic == ZYDIS_MNEMONIC_CVTTSS2SI || mnemonic == ZYDIS_MNEMONIC_CVTSS2SI;
                Line(Write(op0, op0.size, std::format("static_cast<{}>(rx::{}<{}>(rx::Lane<{}>({}, 0)))", Unsigned(op0.size),
                    truncate ? "ConvertTruncate" : "ConvertRound", Signed(op0.size), single ? "float" : "double", source(1))));
                return true;
            }
            case ZYDIS_MNEMONIC_PMOVMSKB:
                Line(Write(op0, op0.size, std::format("rx::ByteMoveMask({})", source(1))));
                return true;
            case ZYDIS_MNEMONIC_MOVMSKPS:
                Line(Write(op0, op0.size, std::format("rx::MoveMask<float>({})", source(1))));
                return true;
            case ZYDIS_MNEMONIC_MOVMSKPD:
                Line(Write(op0, op0.size, std::format("rx::MoveMask<double>({})", source(1))));
                return true;
            case ZYDIS_MNEMONIC_PEXTRB:
            case ZYDIS_MNEMONIC_PEXTRW:
            case ZYDIS_MNEMONIC_PEXTRD:
            case ZYDIS_MNEMONIC_PEXTRQ:
            case ZYDIS_MNEMONIC_EXTRACTPS: {
                const unsigned lane = mnemonic == ZYDIS_MNEMONIC_PEXTRB ? 8 : mnemonic == ZYDIS_MNEMONIC_PEXTRW ? 16 : mnemonic == ZYDIS_MNEMONIC_PEXTRQ ? 64 : 32;
                const unsigned count = 128 / lane;
                const std::string value = std::format("rx::Lane<{}>({}, {})", Unsigned(lane), source(1), ImmediateOf(decoded, 2) % count);
                Line(Write(op0, IsMemory(op0) ? lane : op0.size, value));
                return true;
            }
            default:
                return false;
            }
        }
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_ADDSS: scalar("float", "a + b"); return true;
        case ZYDIS_MNEMONIC_SUBSS: scalar("float", "a - b"); return true;
        case ZYDIS_MNEMONIC_MULSS: scalar("float", "a * b"); return true;
        case ZYDIS_MNEMONIC_DIVSS: scalar("float", "a / b"); return true;
        case ZYDIS_MNEMONIC_MINSS: scalar("float", "rx::MinX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_MAXSS: scalar("float", "rx::MaxX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_SQRTSS: scalar("float", "std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_RCPSS: scalar("float", "1.0f / b"); return true;
        case ZYDIS_MNEMONIC_RSQRTSS: scalar("float", "1.0f / std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_ADDSD: scalar("double", "a + b"); return true;
        case ZYDIS_MNEMONIC_SUBSD: scalar("double", "a - b"); return true;
        case ZYDIS_MNEMONIC_MULSD: scalar("double", "a * b"); return true;
        case ZYDIS_MNEMONIC_DIVSD: scalar("double", "a / b"); return true;
        case ZYDIS_MNEMONIC_MINSD: scalar("double", "rx::MinX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_MAXSD: scalar("double", "rx::MaxX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_SQRTSD: scalar("double", "std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_ADDPS: binary("float", "a + b"); return true;
        case ZYDIS_MNEMONIC_SUBPS: binary("float", "a - b"); return true;
        case ZYDIS_MNEMONIC_MULPS: binary("float", "a * b"); return true;
        case ZYDIS_MNEMONIC_DIVPS: binary("float", "a / b"); return true;
        case ZYDIS_MNEMONIC_MINPS: binary("float", "rx::MinX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_MAXPS: binary("float", "rx::MaxX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_SQRTPS: unary("float", "std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_RCPPS: unary("float", "1.0f / b"); return true;
        case ZYDIS_MNEMONIC_RSQRTPS: unary("float", "1.0f / std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_ADDPD: binary("double", "a + b"); return true;
        case ZYDIS_MNEMONIC_SUBPD: binary("double", "a - b"); return true;
        case ZYDIS_MNEMONIC_MULPD: binary("double", "a * b"); return true;
        case ZYDIS_MNEMONIC_DIVPD: binary("double", "a / b"); return true;
        case ZYDIS_MNEMONIC_MINPD: binary("double", "rx::MinX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_MAXPD: binary("double", "rx::MaxX86(a, b)"); return true;
        case ZYDIS_MNEMONIC_SQRTPD: unary("double", "std::sqrt(b)"); return true;
        case ZYDIS_MNEMONIC_HADDPS: assign(std::format("rx::HorizontalAdd<float>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_HADDPD: assign(std::format("rx::HorizontalAdd<double>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_CMPSS: scalar("float", std::format("rx::CompareMask(a, b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_CMPSD: scalar("double", std::format("rx::CompareMask(a, b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_CMPPS: binary("float", std::format("rx::CompareMask(a, b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_CMPPD: binary("double", std::format("rx::CompareMask(a, b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_UCOMISS:
        case ZYDIS_MNEMONIC_COMISS:
            Line(std::format("rx::CompareFlags<float>(flags, rx::Lane<float>(v{}, 0), rx::Lane<float>({}, 0));", d, source(1)));
            return true;
        case ZYDIS_MNEMONIC_UCOMISD:
        case ZYDIS_MNEMONIC_COMISD:
            Line(std::format("rx::CompareFlags<double>(flags, rx::Lane<double>(v{}, 0), rx::Lane<double>({}, 0));", d, source(1)));
            return true;
        case ZYDIS_MNEMONIC_MOVSS:
        case ZYDIS_MNEMONIC_MOVSD: {
            const std::string lane = mnemonic == ZYDIS_MNEMONIC_MOVSS ? "std::uint32_t" : "std::uint64_t";
            if (IsVector(decoded.Op(1))) Line(std::format("rx::SetLane<{0}>(v{1}, 0, rx::Lane<{0}>(v{2}, 0));", lane, d, VectorIndex(decoded.Op(1).reg.value)));
            else if (IsMemory(decoded.Op(1))) assign(std::format("rx::Low<{0}>(rx::Load<{0}>(ea))", lane));
            else return false;
            return true;
        }
        case ZYDIS_MNEMONIC_CVTSI2SS:
        case ZYDIS_MNEMONIC_CVTSI2SD: {
            const auto& from = decoded.Op(1);
            Line(std::format("rx::SetLane<{}>(v{}, 0, static_cast<{}>(static_cast<{}>({})));", mnemonic == ZYDIS_MNEMONIC_CVTSI2SS ? "float" : "double", d,
                mnemonic == ZYDIS_MNEMONIC_CVTSI2SS ? "float" : "double", Signed(from.size), Read(from, from.size)));
            return true;
        }
        case ZYDIS_MNEMONIC_CVTSS2SD:
            Line(std::format("rx::SetLane<double>(v{}, 0, static_cast<double>(rx::Lane<float>({}, 0)));", d, source(1)));
            return true;
        case ZYDIS_MNEMONIC_CVTSD2SS:
            Line(std::format("rx::SetLane<float>(v{}, 0, static_cast<float>(rx::Lane<double>({}, 0)));", d, source(1)));
            return true;
        case ZYDIS_MNEMONIC_CVTDQ2PS: convert("std::int32_t", "float", 4, "static_cast<float>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTTPS2DQ: convert("float", "std::int32_t", 4, "rx::ConvertTruncate<std::int32_t>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTPS2DQ: convert("float", "std::int32_t", 4, "rx::ConvertRound<std::int32_t>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTDQ2PD: convert("std::int32_t", "double", 2, "static_cast<double>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTTPD2DQ: convert("double", "std::int32_t", 2, "rx::ConvertTruncate<std::int32_t>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTPD2DQ: convert("double", "std::int32_t", 2, "rx::ConvertRound<std::int32_t>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTPS2PD: convert("float", "double", 2, "static_cast<double>(b)"); return true;
        case ZYDIS_MNEMONIC_CVTPD2PS: convert("double", "float", 2, "static_cast<float>(b)"); return true;
        case ZYDIS_MNEMONIC_ROUNDSS: scalar("float", std::format("rx::RoundMode(b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_ROUNDSD: scalar("double", std::format("rx::RoundMode(b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_ROUNDPS: unary("float", std::format("rx::RoundMode(b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_ROUNDPD: unary("double", std::format("rx::RoundMode(b, {})", ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_SHUFPS: assign(std::format("rx::ShuffleFloat(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_SHUFPD: assign(std::format("rx::ShuffleDouble(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_PSHUFD: assign(std::format("rx::Shuffle32({}, {})", source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_PSHUFLW: assign(std::format("rx::ShuffleLowWords({}, {})", source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_PSHUFHW: assign(std::format("rx::ShuffleHighWords({}, {})", source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_PSHUFB: assign(std::format("rx::ShuffleBytes(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PALIGNR: assign(std::format("rx::AlignRight(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_UNPCKLPS: case ZYDIS_MNEMONIC_PUNPCKLDQ: assign(std::format("rx::UnpackLow<std::uint32_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_UNPCKHPS: case ZYDIS_MNEMONIC_PUNPCKHDQ: assign(std::format("rx::UnpackHigh<std::uint32_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_UNPCKLPD: case ZYDIS_MNEMONIC_PUNPCKLQDQ: assign(std::format("rx::UnpackLow<std::uint64_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_UNPCKHPD: case ZYDIS_MNEMONIC_PUNPCKHQDQ: assign(std::format("rx::UnpackHigh<std::uint64_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PUNPCKLBW: assign(std::format("rx::UnpackLow<std::uint8_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PUNPCKHBW: assign(std::format("rx::UnpackHigh<std::uint8_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PUNPCKLWD: assign(std::format("rx::UnpackLow<std::uint16_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PUNPCKHWD: assign(std::format("rx::UnpackHigh<std::uint16_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_MOVLHPS: Line(std::format("v{}.hi = {}.lo;", d, source(1))); return true;
        case ZYDIS_MNEMONIC_MOVHLPS: Line(std::format("v{}.lo = {}.hi;", d, source(1))); return true;
        case ZYDIS_MNEMONIC_MOVHPS: case ZYDIS_MNEMONIC_MOVHPD: Line(std::format("v{}.hi = rx::Load<std::uint64_t>(ea);", d)); return true;
        case ZYDIS_MNEMONIC_MOVLPS: case ZYDIS_MNEMONIC_MOVLPD: Line(std::format("v{}.lo = rx::Load<std::uint64_t>(ea);", d)); return true;
        case ZYDIS_MNEMONIC_MOVDDUP: Line(std::format("{{ const rx::V128 source = {}; v{} = rx::V128{{source.lo, source.lo}}; }}", source(1), d)); return true;
        case ZYDIS_MNEMONIC_MOVSLDUP: assign(std::format("rx::Shuffle32({}, 0xA0)", source(1))); return true;
        case ZYDIS_MNEMONIC_MOVSHDUP: assign(std::format("rx::Shuffle32({}, 0xF5)", source(1))); return true;
        case ZYDIS_MNEMONIC_LDDQU: case ZYDIS_MNEMONIC_MOVNTDQA: assign("rx::LoadVector(ea)"); return true;
        case ZYDIS_MNEMONIC_PADDB: binary("std::uint8_t", "a + b"); return true;
        case ZYDIS_MNEMONIC_PADDW: binary("std::uint16_t", "a + b"); return true;
        case ZYDIS_MNEMONIC_PADDD: binary("std::uint32_t", "a + b"); return true;
        case ZYDIS_MNEMONIC_PADDQ: binary("std::uint64_t", "a + b"); return true;
        case ZYDIS_MNEMONIC_PSUBB: binary("std::uint8_t", "a - b"); return true;
        case ZYDIS_MNEMONIC_PSUBW: binary("std::uint16_t", "a - b"); return true;
        case ZYDIS_MNEMONIC_PSUBD: binary("std::uint32_t", "a - b"); return true;
        case ZYDIS_MNEMONIC_PSUBQ: binary("std::uint64_t", "a - b"); return true;
        case ZYDIS_MNEMONIC_PADDSB: binary("std::int8_t", "rx::Saturate<int, std::int8_t>(int{a} + b)"); return true;
        case ZYDIS_MNEMONIC_PADDSW: binary("std::int16_t", "rx::Saturate<int, std::int16_t>(int{a} + b)"); return true;
        case ZYDIS_MNEMONIC_PSUBSB: binary("std::int8_t", "rx::Saturate<int, std::int8_t>(int{a} - b)"); return true;
        case ZYDIS_MNEMONIC_PSUBSW: binary("std::int16_t", "rx::Saturate<int, std::int16_t>(int{a} - b)"); return true;
        case ZYDIS_MNEMONIC_PADDUSB: binary("std::uint8_t", "rx::Saturate<int, std::uint8_t>(int{a} + b)"); return true;
        case ZYDIS_MNEMONIC_PADDUSW: binary("std::uint16_t", "rx::Saturate<int, std::uint16_t>(int{a} + b)"); return true;
        case ZYDIS_MNEMONIC_PSUBUSB: binary("std::uint8_t", "rx::Saturate<int, std::uint8_t>(int{a} - b)"); return true;
        case ZYDIS_MNEMONIC_PSUBUSW: binary("std::uint16_t", "rx::Saturate<int, std::uint16_t>(int{a} - b)"); return true;
        case ZYDIS_MNEMONIC_PCMPEQB: binary("std::uint8_t", "a == b ? 0xFF : 0"); return true;
        case ZYDIS_MNEMONIC_PCMPEQW: binary("std::uint16_t", "a == b ? 0xFFFF : 0"); return true;
        case ZYDIS_MNEMONIC_PCMPEQD: binary("std::uint32_t", "a == b ? ~0u : 0u"); return true;
        case ZYDIS_MNEMONIC_PCMPEQQ: binary("std::uint64_t", "a == b ? ~0ull : 0ull"); return true;
        case ZYDIS_MNEMONIC_PCMPGTB: binary("std::int8_t", "a > b ? -1 : 0"); return true;
        case ZYDIS_MNEMONIC_PCMPGTW: binary("std::int16_t", "a > b ? -1 : 0"); return true;
        case ZYDIS_MNEMONIC_PCMPGTD: binary("std::int32_t", "a > b ? -1 : 0"); return true;
        case ZYDIS_MNEMONIC_PCMPGTQ: binary("std::int64_t", "a > b ? -1 : 0"); return true;
        case ZYDIS_MNEMONIC_PMULLW: binary("std::uint16_t", "a * b"); return true;
        case ZYDIS_MNEMONIC_PMULLD: binary("std::uint32_t", "a * b"); return true;
        case ZYDIS_MNEMONIC_PMULHW: binary("std::int16_t", "(int{a} * b) >> 16"); return true;
        case ZYDIS_MNEMONIC_PMULHUW: binary("std::uint16_t", "(unsigned{a} * b) >> 16"); return true;
        case ZYDIS_MNEMONIC_PMULUDQ: assign(std::format("rx::MultiplyUnsignedEven(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PMADDWD: assign(std::format("rx::MultiplyAddWords(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PSADBW: assign(std::format("rx::SumAbsoluteDifferences<std::uint8_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PAVGB: binary("std::uint8_t", "(unsigned{a} + b + 1) >> 1"); return true;
        case ZYDIS_MNEMONIC_PAVGW: binary("std::uint16_t", "(unsigned{a} + b + 1) >> 1"); return true;
        case ZYDIS_MNEMONIC_PMINUB: binary("std::uint8_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXUB: binary("std::uint8_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMINSB: binary("std::int8_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXSB: binary("std::int8_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMINUW: binary("std::uint16_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXUW: binary("std::uint16_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMINSW: binary("std::int16_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXSW: binary("std::int16_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMINUD: binary("std::uint32_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXUD: binary("std::uint32_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMINSD: binary("std::int32_t", "a < b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PMAXSD: binary("std::int32_t", "a > b ? a : b"); return true;
        case ZYDIS_MNEMONIC_PABSB: unary("std::int8_t", "b < 0 ? -b : b"); return true;
        case ZYDIS_MNEMONIC_PABSW: unary("std::int16_t", "b < 0 ? -b : b"); return true;
        case ZYDIS_MNEMONIC_PABSD: unary("std::int32_t", "b < 0 ? static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(b)) : b"); return true;
        case ZYDIS_MNEMONIC_PHADDW: assign(std::format("rx::HorizontalAdd<std::uint16_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PHADDD: assign(std::format("rx::HorizontalAdd<std::uint32_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PSLLW: shift("ShiftLeft", "std::uint16_t"); return true;
        case ZYDIS_MNEMONIC_PSLLD: shift("ShiftLeft", "std::uint32_t"); return true;
        case ZYDIS_MNEMONIC_PSLLQ: shift("ShiftLeft", "std::uint64_t"); return true;
        case ZYDIS_MNEMONIC_PSRLW: shift("ShiftRight", "std::uint16_t"); return true;
        case ZYDIS_MNEMONIC_PSRLD: shift("ShiftRight", "std::uint32_t"); return true;
        case ZYDIS_MNEMONIC_PSRLQ: shift("ShiftRight", "std::uint64_t"); return true;
        case ZYDIS_MNEMONIC_PSRAW: shift("ShiftRightArithmetic", "std::uint16_t"); return true;
        case ZYDIS_MNEMONIC_PSRAD: shift("ShiftRightArithmetic", "std::uint32_t"); return true;
        case ZYDIS_MNEMONIC_PSLLDQ: assign(std::format("rx::ByteShiftLeft(v{}, {})", d, ImmediateOf(decoded, 1))); return true;
        case ZYDIS_MNEMONIC_PSRLDQ: assign(std::format("rx::ByteShiftRight(v{}, {})", d, ImmediateOf(decoded, 1))); return true;
        case ZYDIS_MNEMONIC_PACKSSWB: assign(std::format("rx::Pack<std::int16_t, std::int8_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PACKSSDW: assign(std::format("rx::Pack<std::int32_t, std::int16_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PACKUSWB: assign(std::format("rx::Pack<std::int16_t, std::uint8_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PACKUSDW: assign(std::format("rx::Pack<std::int32_t, std::uint16_t>(v{}, {})", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXBW: assign(std::format("rx::Extend<std::uint8_t, std::uint16_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXBD: assign(std::format("rx::Extend<std::uint8_t, std::uint32_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXBQ: assign(std::format("rx::Extend<std::uint8_t, std::uint64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXWD: assign(std::format("rx::Extend<std::uint16_t, std::uint32_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXWQ: assign(std::format("rx::Extend<std::uint16_t, std::uint64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVZXDQ: assign(std::format("rx::Extend<std::uint32_t, std::uint64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXBW: assign(std::format("rx::Extend<std::int8_t, std::int16_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXBD: assign(std::format("rx::Extend<std::int8_t, std::int32_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXBQ: assign(std::format("rx::Extend<std::int8_t, std::int64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXWD: assign(std::format("rx::Extend<std::int16_t, std::int32_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXWQ: assign(std::format("rx::Extend<std::int16_t, std::int64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PMOVSXDQ: assign(std::format("rx::Extend<std::int32_t, std::int64_t>({})", source(1))); return true;
        case ZYDIS_MNEMONIC_PTEST: Line(std::format("rx::TestFlags(flags, v{}, {});", d, source(1))); return true;
        case ZYDIS_MNEMONIC_BLENDPS: assign(std::format("rx::Blend<std::uint32_t>(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_BLENDPD: assign(std::format("rx::Blend<std::uint64_t>(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_PBLENDW: assign(std::format("rx::Blend<std::uint16_t>(v{}, {}, {})", d, source(1), ImmediateOf(decoded, 2))); return true;
        case ZYDIS_MNEMONIC_BLENDVPS: assign(std::format("rx::BlendVariable<float>(v{}, {}, v0)", d, source(1))); return true;
        case ZYDIS_MNEMONIC_BLENDVPD: assign(std::format("rx::BlendVariable<double>(v{}, {}, v0)", d, source(1))); return true;
        case ZYDIS_MNEMONIC_PBLENDVB: assign(std::format("rx::BlendBytes(v{}, {}, v0)", d, source(1))); return true;
        case ZYDIS_MNEMONIC_INSERTPS:
            assign(std::format("rx::InsertFloat(v{}, {}, {}, {})", d, source(1), ImmediateOf(decoded, 2), IsMemory(decoded.Op(1)) ? "true" : "false"));
            return true;
        case ZYDIS_MNEMONIC_PINSRB:
        case ZYDIS_MNEMONIC_PINSRW:
        case ZYDIS_MNEMONIC_PINSRD:
        case ZYDIS_MNEMONIC_PINSRQ: {
            const unsigned lane = mnemonic == ZYDIS_MNEMONIC_PINSRB ? 8 : mnemonic == ZYDIS_MNEMONIC_PINSRW ? 16 : mnemonic == ZYDIS_MNEMONIC_PINSRQ ? 64 : 32;
            Line(std::format("rx::SetLane<{0}>(v{1}, {2}, {3});", Unsigned(lane), d, ImmediateOf(decoded, 2) % (128 / lane), Read(decoded.Op(1), lane)));
            return true;
        }
        default:
            return false;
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
    source << "#include \"rx/Vector.hpp\"\n\n";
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
