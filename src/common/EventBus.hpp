#pragma once

#include <functional>
#include <vector>
#include <unordered_map>
#include <typeindex>
#include <mutex>
#include <memory>

namespace dope {

class EventBus {
public:
    static EventBus& Instance() {
        static EventBus instance;
        return instance;
    }

    template <typename EventType>
    using Handler = std::function<void(const EventType&)>;

    template <typename EventType>
    void Subscribe(Handler<EventType> handler) {
        std::lock_guard<std::mutex> lock(mtx_);
        auto typeIdx = std::type_index(typeid(EventType));
        
        auto wrapper = [handler](const void* eventPtr) {
            handler(*static_cast<const EventType*>(eventPtr));
        };
        
        subscribers_[typeIdx].push_back(wrapper);
    }

    template <typename EventType>
    void Publish(const EventType& event) {
        std::vector<std::function<void(const void*)>> handlersCopy;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            auto it = subscribers_.find(std::type_index(typeid(EventType)));
            if (it != subscribers_.end()) {
                handlersCopy = it->second;
            }
        }
        
        for (const auto& handler : handlersCopy) {
            handler(&event);
        }
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(mtx_);
        subscribers_.clear();
    }

private:
    EventBus() = default;
    ~EventBus() = default;
    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    std::mutex mtx_;
    std::unordered_map<std::type_index, std::vector<std::function<void(const void*)>>> subscribers_;
};

} // namespace dope
