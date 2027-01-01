#include "../player/GameOptions.hpp"

#include <cstdio>
#include <cstdlib>

namespace {

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(1);
}

}

int main() {
    using rx::player::GameOption;
    using rx::player::ParseGameOptions;
    Check(ParseGameOptions("").set.empty() && ParseGameOptions("\n  \r\n# a note\n").refused.empty(), "empty text and notes set nothing");
    const auto parsed = ParseGameOptions("APS5_ONE = 1\r\n  MVK_CONFIG_TWO=0 # a note\nenv.ANYPS5_THREE = a b=c\nRX_FOUR = 4");
    Check(parsed.refused.empty() && parsed.set.size() == 4u, "every line was read");
    Check(parsed.set[0] == GameOption{"APS5_ONE", "1"}, "spaces and a carriage return are not part of a value");
    Check(parsed.set[1] == GameOption{"MVK_CONFIG_TWO", "0"}, "a note after a value is not part of it");
    Check(parsed.set[2] == GameOption{"ANYPS5_THREE", "a b=c"}, "a value may hold spaces and equals signs");
    Check(parsed.set[3] == GameOption{"RX_FOUR", "4"}, "the last line needs no line end");
    const auto again = ParseGameOptions("APS5_ONE=1\nAPS5_TWO=2\nAPS5_ONE=3");
    Check(again.set.size() == 2u && again.set[1] == GameOption{"APS5_ONE", "3"}, "the last value of a name counts");
    const auto refused = ParseGameOptions("PATH=/tmp\nDYLD_INSERT_LIBRARIES=x\nAPS5_\nAPS5_=1\naps5_one=1\nAPS5_ONE\nAPS5_ONE=\nMVK_CONFIG_A B=1\nANYPS5_VULKAN_LIBRARY=x\nANYPS5_SHADER_CACHE_DIR=x\nAPS5_DIRECT_MEMORY_FOLDER=x");
    Check(refused.set.empty() && refused.refused.size() == 11u, "other names, missing values and the player's own paths are refused");
    Check(refused.refused.front() == "PATH=/tmp", "a refused line is kept as it was written");
    std::puts("ok game options");
    return 0;
}
