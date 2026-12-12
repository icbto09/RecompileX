#ifndef CORE_RECOMPILER_SRC_TRANSLATOR_HPP
#define CORE_RECOMPILER_SRC_TRANSLATOR_HPP

#include "ElfImage.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace rx {

struct TranslationReport {
    std::size_t functions = 0;
    std::size_t instructions = 0;
    std::size_t unsupportedInstructions = 0;
    std::map<std::string, std::size_t> unsupported;
};

struct TranslationOutput {
    std::string source;
    TranslationReport report;
};

TranslationOutput Translate(const ElfImage& image, const std::vector<ImageSymbol>& functions);

}

#endif
