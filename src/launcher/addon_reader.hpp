#pragma once
#include "platform/ctr_content.hpp"
#include <chrono>
#include <future>
#include <optional>
#include <utility>

namespace rgds {
// Looks for a 3DS game's updates, extra content and mods on a worker: a card just put in answers slowly. Asked again
// while it looks, it takes the newest question next, so nothing waits for the card.
class AddonReader {
    using Question = std::pair<std::filesystem::path, std::filesystem::path>; // the game, the index cache
    std::future<ctr_content::Addons> worker;
    std::optional<Question> next;

public:
    bool pending() const { return worker.valid(); }

    void request(const std::filesystem::path& game, const std::filesystem::path& cache) {
        if (pending()) {
            next = Question{game, cache};
            return;
        }
        worker = std::async(std::launch::async, [game, cache] { return ctr_content::find(game, cache); });
    }

    std::optional<ctr_content::Addons> poll() {
        if (!pending() || worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return {};
        }
        auto found = worker.get();
        if (const auto question = std::exchange(next, std::nullopt)) {
            request(question->first, question->second);
            return {};
        }
        return found;
    }
};
} // namespace rgds
