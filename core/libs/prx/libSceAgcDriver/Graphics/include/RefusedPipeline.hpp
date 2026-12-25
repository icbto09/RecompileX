#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_REFUSEDPIPELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_REFUSEDPIPELINE_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <type_traits>

namespace AgcDriver::Graphics {

struct PipelineRefused : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[nodiscard]] VkResult PipelineCreateResult(VkResult created);
void SetPipelineCreateResultForTest(VkResult (*result)(VkResult created));
[[nodiscard]] unsigned RefusedPipelineRetries();
[[nodiscard]] std::chrono::milliseconds RefusedPipelinePause();
std::uint64_t MakeRoomForShaderCompiler(const Context& context);
void PauseBeforePipelineRetry(const std::function<bool()>& stop = {});

class RefusedPipelineBuild {
public:
    RefusedPipelineBuild(const Context& context, std::size_t words, bool retry);
    void Refused(const char* error, const std::function<void()>& remember);

private:
    const Context& context;
    unsigned retries;
    unsigned attempts = 0;
};

template <typename Build>
std::invoke_result_t<Build&> BuildRefusablePipeline(const Context& context, std::size_t words, bool retry, Build&& build, const std::function<void()>& remember) {
    RefusedPipelineBuild attempts(context, words, retry);
    for (;;) {
        try {
            return build();
        } catch (const PipelineRefused& refusal) {
            attempts.Refused(refusal.what(), remember);
        }
    }
}

}

#endif
