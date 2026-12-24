#ifndef CORE_RECOMPILER_SRC_MEMORYPLAN_HPP
#define CORE_RECOMPILER_SRC_MEMORYPLAN_HPP

#include "Translator.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rx {

struct MemoryPlan {
    std::string title;
    ConstantChanges changes;
};

MemoryPlan ParseMemoryPlan(std::string_view text);
std::string MemoryPlanMismatch(const ElfImage& image, const ConstantChanges& changes);
void RequireAppliedChanges(const ConstantChanges& changes, const std::vector<std::uint64_t>& applied);

}

#endif
