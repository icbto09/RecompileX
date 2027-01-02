#pragma once

#include "type-database/SceneSettings.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace rx::player {

template <class Host>
class RenderSwitches {
public:
    static constexpr float SmallScale = 0.25f;

    void Start(const type_database::Image& image, float scale, std::chrono::milliseconds settle, std::chrono::milliseconds interval) {
        offered_.store(true);
        std::thread([this, image, scale, settle, interval] { Run(image, scale == 0 ? SmallScale : scale, settle, interval); }).detach();
    }

    bool Offered() const { return offered_.load(); }
    bool SmallPicture() const { return small_.load(); }
    bool Effects() const { return effects_.load(); }

    void SetSmallPicture(bool small) { Change(small_, small); }
    void SetEffects(bool effects) { Change(effects_, effects); }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::atomic<bool> offered_{false};
    std::atomic<bool> small_{false};
    std::atomic<bool> effects_{true};
    bool news_ = false;

    void Change(std::atomic<bool>& value, bool wanted) {
        {
            std::lock_guard lock(mutex_);
            value.store(wanted);
            news_ = true;
        }
        changed_.notify_one();
    }

    void Run(const type_database::Image& image, float scale, std::chrono::milliseconds settle, std::chrono::milliseconds interval) {
        static constexpr const char* None[] = {nullptr};
        std::this_thread::sleep_for(settle);
        type_database::Reader<Host> reader(image, None, None);
        if (!reader.Prepare()) {
            offered_.store(false);
            return;
        }
        type_database::SceneSettings<Host> settings(image, reader);
        if (!settings.Known()) {
            offered_.store(false);
            return;
        }
        settings.Show();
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
            const bool applied = settings.Apply(small ? scale : 1.0f, effects);
            clean = applied && !small && effects;
        }
    }
};

}
