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
    const ArkBattleEventsApiV1* service;

    Reader reader; // game thread
    std::atomic<bool> pending{false};
    std::atomic<std::uint64_t> request{0};
    std::mutex mutex;
    std::unique_ptr<Snapshot> inbox;

    // Render-thread state
    DamageLog log;
    Panel panel;
    Snapshot view;
    std::map<std::string, Operator> seen;
    Clock::time_point next_read{}, next_sample{}, submitted{};
    std::array<ArkEventV1, 512> buffer{};

    Plugin(const ArkPluginApiV1* api, const ArkBattleEventsApiV1* events)
        : host(api), service(events) {}

    static void sample(void* self) {
        auto& p = *static_cast<Plugin*>(self);
        const auto battle = p.request.load();
        try {
            auto data = std::make_unique<Snapshot>();
            try {
                ArkBattleFrameV1 frame;
                if (!battle || (p.service->frame(&frame) && frame.battle == battle))
                    *data = p.reader.sample(battle);
            } catch (const std::exception& ex) {
                data->battle = battle;
                data->error = ex.what();
            }
            std::lock_guard lock(p.mutex);
            p.inbox = std::move(data);
        } catch (...) {
            p.host->log(p.host->owner, 3, "is_stats: game task failed");
        }
        p.pending.store(false);
    }

    void update() {
        const auto now = Clock::now();
        if (now < next_read) return;
        next_read = now + 80ms;
        const auto before = log.stats.battle;
        const auto ended = log.stats.ended;
        for (int batch = 0; batch < 4; ++batch) {
            ArkReadStatusV1 status;
            const auto n = service->read(log.stats.sequence, buffer.data(), buffer.size(), &status);
            for (std::size_t i = 0; i < n; ++i) log.consume(buffer[i]);
            if (status.overrun) log.stats.partial = true;
            if (n < buffer.size() || log.stats.sequence == status.newest_sequence) break;
            next_read = now;
        }
        if (before != log.stats.battle) {
            seen.clear();
            panel.target = 0;
            panel.selected.clear();
        }
        if (before != log.stats.battle || ended != log.stats.ended) {
            next_sample = now;
            view = {};
        }
        if (host->test_host) return;
        const auto current = log.stats.ended ? 0 : log.stats.battle;
        std::unique_ptr<Snapshot> data;
        {
            std::lock_guard lock(mutex);
            data = std::move(inbox);
        }
        if (data && data->battle == current) {
            view = std::move(*data);
            if (current) {
                for (const auto& [id, op] : view.units) {
                    auto& last = seen[id];
                    last = op;
                    last.deployed = false;
                    last.active = false;
                }
            }
        }
        // Retain names for operators who retreated, never present stale combat panels as live.
        if (current || log.stats.ended) {
            for (const auto& [id, op] : seen)
                if (log.stats.rows.contains(id)) view.units.try_emplace(id, op);
        }
        if (current) schedule(now, current);
    }

    void schedule(Clock::time_point now, std::uint64_t battle) {
        if (host->test_host || now < next_sample || pending.exchange(true)) return;
        request.store(battle);
        submitted = now;
        next_sample = now + (battle ? 300ms : 1500ms);
        if (!host->queue_game_task(host->owner, sample, this)) {
            pending.store(false);
            view = {};
            view.error = "无法提交读取任务";
        }
    }

    static void frame(void* user, const ArkFrameV1*) {
        static_cast<Plugin*>(user)->update();
    }

    static void draw(void* user, const ArkFrameV1* frame) {
        auto& p = *static_cast<Plugin*>(user);
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(frame->imgui_context));
        auto display = ImGui::GetIO().DisplaySize;
        ui::fitting_window_layout({810, 535}, {std::max(18.f, display.x - 834), 466});
        if (ImGui::Begin("集成战略  /  战局分析###ArkISStats")) {
            const auto now = Clock::now();
            if (!p.log.stats.battle || p.log.stats.ended) p.schedule(now, 0);
            if (p.pending.load() && now - p.submitted > 3s) {
                p.view = {};
                p.view.error = "等待游戏线程，请检查伤害统计插件与客户端版本";
            }
            p.panel.draw(p.view, p.log, p.host->test_host != 0);
        }
        ImGui::End();
    }
};

std::unique_ptr<Plugin> instance;

} // namespace
} // namespace ark::is_stats

ARK_EXPORT const ArkPluginInfoV1* ark_plugin_query() {
    static constexpr const char* deps[] = {"damage_meter.dll"};
    static const ArkPluginInfoV1 info{sizeof(ArkPluginInfoV1), ARK_ABI_VERSION, IMGUI_VERSION_NUM,
        "IS Stats / 集成战略", "0.1.0", "IS Stats", ARK_PLUGIN_DEFAULT, deps, 1};
    return &info;
}

ARK_EXPORT bool ark_plugin_initialize(const ArkPluginApiV1* api) {
    using namespace ark::is_stats;
    if (instance || !api || api->size < sizeof(*api) || api->abi_version != ARK_ABI_VERSION ||
        api->imgui_version != IMGUI_VERSION_NUM || !api->require_service || !api->on_frame ||
        !api->on_draw || !api->queue_game_task || !api->log) return false;
    const auto* events = static_cast<const ArkBattleEventsApiV1*>(api->require_service(
        api->owner, ARK_BATTLE_SERVICE_NAME, ARK_BATTLE_ABI_VERSION, sizeof(ArkBattleEventsApiV1)));
    if (!events || events->size < sizeof(*events) || events->abi_version != ARK_BATTLE_ABI_VERSION ||
        !events->read || !events->frame) return false;
    instance = std::make_unique<Plugin>(api, events);
    return api->on_frame(api->owner, Plugin::frame, instance.get()) &&
           api->on_draw(api->owner, Plugin::draw, instance.get());
}

ARK_EXPORT bool ark_plugin_shutdown() {
    // The host drains the draw/frame callbacks and game task before shutdown.
    ark::is_stats::instance.reset();
    return true;
}
