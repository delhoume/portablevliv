#include "recent_history.hpp"

#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
}

int main() {
    try {
        std::vector<std::string> recent, navigation;
        size_t index = 0;
        for (const char *source : {"a", "b", "c"})
            update_recent_history(recent, navigation, index, source, false);
        update_recent_history(recent, navigation, index, navigation[index - 1], true);
        require(recent == std::vector<std::string>({"a", "c", "b"}) &&
                navigation == std::vector<std::string>({"a", "b", "c"}) && index == 1,
                "Previous should update recency without changing navigation order");
        update_recent_history(recent, navigation, index, navigation[index - 1], true);
        require(recent == std::vector<std::string>({"c", "b", "a"}) && index == 0,
                "Repeated previous navigation should not bounce");
        update_recent_history(recent, navigation, index, navigation[index + 1], true);
        require(recent == std::vector<std::string>({"c", "a", "b"}) && index == 1,
                "Next should update recency and retain navigation order");
        update_recent_history(recent, navigation, index, "c", false);
        require(recent == std::vector<std::string>({"a", "b", "c"}) &&
                navigation == recent && index == 2,
                "Direct reopen should become the newest navigation entry");
        for (int i = 0; i < 50; ++i)
            update_recent_history(recent, navigation, index, std::to_string(i), false);
        require(recent.size() == 50 && recent.front() == "0" && recent.back() == "49",
                "Recent list should retain only the 50 newest entries");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
