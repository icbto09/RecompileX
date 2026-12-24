#include "Inventory.hpp"
#include "TestImage.hpp"

#include <cstdio>
#include <string>

int main(int count, char** arguments) {
    if (count != 2) return 2;
    const std::uint8_t* image = LoadTestImage(arguments[1]);
    if (image == nullptr) return 2;
    const auto library = stop_report::InspectLibrary(image, [](std::uint32_t ordinal, const char* path) { std::printf("library %u %s\n", ordinal, path); });
    stop_report::EachImport(library, [](std::uint32_t ordinal, const char* name) { std::printf("import %u %s\n", ordinal, name); });
    stop_report::EachText(library, [](const char* text, std::uint64_t bytes) { std::printf("text %s\n", std::string(text, bytes).c_str()); });
    return 0;
}
