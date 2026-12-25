#pragma once

#include "MetalKernel.hpp"

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class WaveGroups {
public:
    static bool Offer() {
        uint32_t compared = 0;
        uint32_t wrong = 0;
        MetalKernel<Host>::Run(Source, {16, uint64_t{Groups} * Threads * 16, Groups, Threads}, [](uint32_t*) {}, [&](const uint32_t*, const uint32_t* outputs) {
            for (uint32_t group = 0; group < Groups; ++group) {
                uint64_t seen = 0;
                for (uint32_t thread = 0; thread < Threads; ++thread, outputs += 4) {
                    const uint32_t lane = outputs[0] * Width + outputs[1];
                    const bool fits = outputs[1] < Width && lane < Threads && outputs[2] == Width && outputs[3] == Threads / Width && (seen >> lane & 1) == 0;
                    if (fits) seen |= uint64_t{1} << lane;
                    else ++wrong;
                    ++compared;
                }
            }
        });
        offered = compared != 0 && wrong == 0;
        typename Host::Line line;
        line.Text(" threads in groups of 32");
        line.Decimal(compared);
        line.Text(" wrong");
        line.Decimal(wrong);
        line.Text(offered ? " wide waves offered to the driver" : " wide waves not offered to the driver");
        line.Write();
        return offered;
    }

    static void Adjust(uint32_t type, void* found) {
        constexpr uint32_t SubgroupSizes = 1000225000;
        constexpr uint32_t ComputeStage = 32;
        if (!offered || type != SubgroupSizes) return;
        auto* const sizes = static_cast<Sizes*>(found);
        if (sizes->largest != Width) return;
        sizes->smallest = Width;
        sizes->fixedStages |= ComputeStage;
    }

private:
    struct Sizes {
        uint32_t type;
        void* next;
        uint32_t smallest;
        uint32_t largest;
        uint32_t mostInGroup;
        uint32_t fixedStages;
    };

    static constexpr uint32_t Width = 32;
    static constexpr uint32_t Threads = 64;
    static constexpr uint32_t Groups = 256;
    static constexpr char Source[] = "#include <metal_stdlib>\nusing namespace metal;\n"
        "kernel void main0(device uint4* output [[buffer(1)]], uint at [[thread_position_in_grid]], uint part [[simdgroup_index_in_threadgroup]], uint lane [[thread_index_in_simdgroup]], "
        "uint width [[threads_per_simdgroup]], uint parts [[simdgroups_per_threadgroup]])\n{\n    output[at] = uint4(part, lane, width, parts);\n}\n";

    static inline bool offered = false;
};

}
