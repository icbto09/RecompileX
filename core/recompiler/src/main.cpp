#include "ElfImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int Usage() {
    std::cerr << "usage: rx <input.elf> -o <output.cpp> [--function <name>]... [--report]\n";
    return 2;
}

}

int main(int argc, char** argv) {
    try {
        std::string input;
        std::string output;
        std::vector<std::string> names;
        bool report = false;
        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "-o" && index + 1 < argc) output = argv[++index];
            else if (argument == "--function" && index + 1 < argc) names.push_back(argv[++index]);
            else if (argument == "--report") report = true;
            else if (!argument.empty() && argument[0] != '-' && input.empty()) input = argument;
            else return Usage();
        }
        if (input.empty() || output.empty()) return Usage();

        const auto image = rx::ElfImage::Load(input);
        std::vector<rx::ImageSymbol> functions;
        if (names.empty()) {
            functions = image.Functions();
        } else {
            for (const auto& name : names) {
                const auto function = image.FunctionNamed(name);
                if (!function) {
                    std::cerr << "rx: " << input << " has no function named " << name << "\n";
                    return 1;
                }
                functions.push_back(*function);
            }
            std::sort(functions.begin(), functions.end(), [](const rx::ImageSymbol& left, const rx::ImageSymbol& right) { return left.address < right.address; });
        }

        const auto translation = rx::Translate(image, functions);
        std::ofstream stream(output, std::ios::binary);
        if (!stream) {
            std::cerr << "rx: cannot write " << output << "\n";
            return 1;
        }
        stream << translation.source;

        const auto& summary = translation.report;
        std::cout << "rx: " << summary.functions << " functions, " << summary.instructions << " instructions, " << summary.unsupportedInstructions
                  << " without a translation\n";
        if (report) {
            std::vector<std::pair<std::string, std::size_t>> missing(summary.unsupported.begin(), summary.unsupported.end());
            std::sort(missing.begin(), missing.end(), [](const auto& left, const auto& right) { return left.second > right.second; });
            for (const auto& [mnemonic, count] : missing) std::cout << "  " << count << "\t" << mnemonic << "\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "rx: " << error.what() << "\n";
        return 1;
    }
}
