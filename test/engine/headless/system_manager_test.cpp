#include <Framework/SystemManager.h>
#include <stdexcept>
#include <vector>

using Engine::SystemManager;

namespace {
    void Check(bool ok) {
        if (!ok) throw std::runtime_error("SystemManager contract failed");
    }

    template <class F>
    void ExpectFailure(F operation) {
        try {
            operation();
        } catch (const std::logic_error &) {
            return;
        }
        Check(false);
    }

    struct Service {
        std::vector<int> &events;
        explicit Service(std::vector<int> &log) : events(log) {
            events.push_back(1);
        }
        ~Service() {
            events.push_back(4);
        }
    };

    struct Client {
        SystemManager &systems;
        explicit Client(SystemManager &manager) : systems(manager) {
            systems.Get<Service>().events.push_back(2);
        }
        ~Client() {
            ExpectFailure([&] { systems.Create<int>(); });
            systems.Get<Service>().events.push_back(3);
        }
    };

    struct Failed {
        explicit Failed(SystemManager &manager) {
            ExpectFailure([&] { manager.Create<int>(); });
            throw std::logic_error("startup");
        }
    };
} // namespace

int main() {
    {
        struct Base {
            int value = 7;
        };
        struct Interface {
            int id = 42;
        };
        struct Concrete : Base, Interface {
            int &count;
            explicit Concrete(int &counter) : count(counter) {
            }
            ~Concrete() {
                ++count;
            }
        };
        int destroyed = 0;
        SystemManager registry;
        auto &service = registry.Create<Interface, Concrete>(destroyed);
        Check(service.id == 42 && &service == registry.TryGet<Interface>());
        registry.Shutdown();
        registry.Shutdown();
        Check(destroyed == 1 && !registry.Contains<Interface>());
    }
    std::vector<int> log;
    SystemManager first;
    SystemManager second;
    ExpectFailure([&] { first.Get<Service>(); });
    auto &service = first.Create<Service>(log);
    Check(first.TryGet<Service>() == &service && !second.Contains<Service>());
    ExpectFailure([&] { first.Create<Service>(log); });
    first.Create<Client>(first);
    ExpectFailure([&] { first.Create<Failed>(first); });
    Check(!first.Contains<Failed>() && first.Contains<Client>());
    first.Shutdown();
    first.Shutdown();
    Check(!first.Contains<Service>() && !first.Contains<Client>());
    Check(log == std::vector<int>{1, 2, 3, 4});
    log.clear();
    ExpectFailure([&] {
        SystemManager rollback;
        rollback.Create<Service>(log);
        rollback.Create<Client>(rollback);
        rollback.Create<Failed>(rollback);
    });
    Check(log == std::vector<int>{1, 2, 3, 4});
}
