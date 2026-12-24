#include "TestImage.hpp"

#include <cinttypes>
#include <cstdio>

int main(int count, char** arguments) {
    if (count < 3) return 2;
    std::uint8_t* image = LoadTestImage(arguments[1]);
    if (image == nullptr) return 2;
    for (int index = 2; index < count; ++index) {
        std::printf("%s", arguments[index]);
        stop_report::RebindImport(image, arguments[index], 0x1234, [&](std::uint64_t slot, std::uint64_t) {
            std::printf(" 0x%016" PRIx64, slot - reinterpret_cast<std::uint64_t>(image));
            return true;
        });
        std::printf("\n");
    }
    return 0;
}
