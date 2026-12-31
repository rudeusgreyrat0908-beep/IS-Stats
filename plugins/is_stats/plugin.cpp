#include "panel.h"
#include "reader.h"
#include "../common/window_layout.h"

#include <ark/plugin.h>
#include <imgui.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

namespace ark::is_stats {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Plugin {
    const ArkPluginApiV1* host;
    Reader reader;
    std::atomic<bool> pending{false};
    std::mutex mutex;
    std::unique_ptr<Snapshot> inbox;
    Panel panel;
    Snapshot view;
    Clock::time_point next_sample{}, submitted{};

    explicit Plugin(const ArkPluginApiV1* api) : host(api) {
        if (api->root_directory) {
            const std::string utf8(api->root_directory);
            const std::filesystem::path root(std::u8string(utf8.begin(), utf8.end()));
            panel.catalog.load(root / "is_stats.tsv");
        }
    }

    static void sample(void* self) {
        auto& p = *static_cast<Plugin*>(self);
        try {
            auto data = std::make_unique<Snapshot>();
            try { *data = p.reader.sample(); }
            catch (const std::exception& ex) { data->error = ex.what(); }
            std::lock_guard lock(p.mutex);
            p.inbox = std::move(data);
        } catch (...) {
            p.host->log(p.host->owner, 3, "is_stats: game task failed");
        }
        p.pending.store(false);
    }

    void update() {
        if (host->test_host) return;
        const auto now = Clock::now();
        {
            std::lock_guard lock(mutex);
            if (inbox) {
                view = std::move(*inbox);
                inbox.reset();
            }
        }
        if (pending.load() && now - submitted > 3s) {
            view = {};
            view.error = "等待游戏线程，请检查框架和 Damage Meter。";
        }
        if (now < next_sample || pending.exchange(true)) return;
        submitted = now;
        next_sample = now + (view.battle ? 500ms : 700ms);
        if (!host->queue_game_task(host->owner, sample, this)) {
            pending.store(false);
            view = {};
            view.error = "无法提交读取任务";
        }
    }

    static void draw(void* user, const ArkFrameV1* frame) {
        auto& p = *static_cast<Plugin*>(user);
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(frame->imgui_context));
        auto display = ImGui::GetIO().DisplaySize;
        ui::fitting_window_layout({850, 610}, {std::max(18.f, display.x - 872), 310});
        if (ImGui::Begin("集成战略  /  战局分析###ArkISStats")) {
            p.update();
            p.panel.draw(p.view, p.host->test_host != 0);
        }
        ImGui::End();
    }
};

std::unique_ptr<Plugin> instance;
} // namespace
} // namespace ark::is_stats

ARK_EXPORT const ArkPluginInfoV1* ark_plugin_query() {
    // This framework revision pumps game tasks from damage_meter. No event service is consumed.
    static constexpr const char* deps[] = {"damage_meter.dll"};
    static const ArkPluginInfoV1 info{sizeof(ArkPluginInfoV1), ARK_ABI_VERSION, IMGUI_VERSION_NUM,
        "IS Stats / 集成战略", "0.3.0", "IS Stats", ARK_PLUGIN_DEFAULT, deps, 1};
    return &info;
}

ARK_EXPORT bool ark_plugin_initialize(const ArkPluginApiV1* api) {
    using namespace ark::is_stats;
    if (instance || !api || api->size < sizeof(*api) || api->abi_version != ARK_ABI_VERSION ||
        api->imgui_version != IMGUI_VERSION_NUM || !api->on_draw ||
        !api->queue_game_task || !api->log) return false;
    try {
        instance = std::make_unique<Plugin>(api);
        if (api->on_draw(api->owner, Plugin::draw, instance.get())) return true;
        instance.reset();
    } catch (...) { instance.reset(); }
    return false;
}

ARK_EXPORT bool ark_plugin_shutdown() {
    ark::is_stats::instance.reset();
    return true;
}
