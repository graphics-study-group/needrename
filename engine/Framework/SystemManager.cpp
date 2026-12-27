#include "SystemManager.h"

namespace Engine {
    SystemManager::~SystemManager() {
        Shutdown();
    }

    void SystemManager::Publish(Entry entry) {
        const auto key = entry.key;
        m_entries.push_back(std::move(entry));
        try {
            m_index.emplace(key, m_entries.size() - 1);
        } catch (...) {
            m_entries.pop_back();
            throw;
        }
    }

    const SystemManager::Entry *SystemManager::Lookup(std::type_index key) const noexcept {
        auto it = m_index.find(key);
        return it == m_index.end() ? nullptr : &m_entries[it->second];
    }

    void SystemManager::Shutdown() noexcept {
        if (m_closed || m_creating) return;
        m_closed = true;
        while (!m_entries.empty()) {
            auto &entry = m_entries.back();
            if (entry.stop) entry.stop(entry.service);
            m_index.erase(entry.key);
            m_entries.pop_back();
        }
    }
} // namespace Engine
