#pragma once

#include "type-database/DetailSettings.hpp"
#include "type-database/SceneSettings.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace rx::player {

template <class Host>
class RenderSwitches {
public:
    static constexpr float SmallScale = 0.25f;

    void Start(const type_database::Image& image, float scale, const char* detailRules, std::chrono::milliseconds settle, std::chrono::milliseconds interval) {
        offered_.store(true);
        detailOffered_.store(true);
        const std::string rules = detailRules == nullptr ? "" : detailRules;
        std::thread([this, image, scale, rules, settle, interval] { Run(image, scale == 0 ? SmallScale : scale, rules, settle, interval); }).detach();
    }

    bool Offered() const { return offered_.load(); }
    bool DetailOffered() const { return detailOffered_.load(); }
    bool SmallPicture() const { return small_.load(); }
    bool Effects() const { return effects_.load(); }
    bool LowDetail() const { return lowDetail_.load(); }

    void SetSmallPicture(bool small) { Change(small_, small); }
    void SetEffects(bool effects) { Change(effects_, effects); }
    void SetLowDetail(bool low) { Change(lowDetail_, low); }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::atomic<bool> offered_{false};
    std::atomic<bool> detailOffered_{false};
    std::atomic<bool> small_{false};
    std::atomic<bool> effects_{true};
    std::atomic<bool> lowDetail_{false};
    bool news_ = false;

    void Change(std::atomic<bool>& value, bool wanted) {
        {
            std::lock_guard lock(mutex_);
            value.store(wanted);
            news_ = true;
        }
        changed_.notify_one();
    }

    void Run(const type_database::Image& image, float scale, const std::string& rules, std::chrono::milliseconds settle, std::chrono::milliseconds interval) {
        static constexpr const char* None[] = {nullptr};
        std::this_thread::sleep_for(settle);
        type_database::Reader<Host> reader(image, None, None);
        if (!reader.Prepare()) {
            detailOffered_.store(false);
            offered_.store(false);
            return;
        }
        type_database::SceneSettings<Host> settings(image, reader);
        type_database::DetailSettings<Host> detail(image, reader, rules.c_str());
        offered_.store(settings.Known());
        detailOffered_.store(detail.Known());
        if (!settings.Known() && !detail.Known()) return;
        settings.Show();
        detail.Show();
        bool clean = true;
        for (;;) {
            {
                std::unique_lock lock(mutex_);
                const auto news = [this] { return news_; };
                if (clean) changed_.wait(lock, news);
                else changed_.wait_for(lock, interval, news);
                news_ = false;
            }
            const bool small = small_.load();
            const bool effects = effects_.load();
            const bool low = lowDetail_.load();
            const bool lowered = detail.Apply(low);
            const bool applied = settings.Apply(small ? scale : 1.0f, effects) || !settings.Known();
            clean = applied && lowered && !small && effects && !low;
        }
    }
};

}
