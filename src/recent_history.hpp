#ifndef VLIV_PORTABLE_RECENT_HISTORY_HPP
#define VLIV_PORTABLE_RECENT_HISTORY_HPP

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

inline void update_recent_history(std::vector<std::string>& recent,
                                  std::vector<std::string>& navigation,
                                  size_t& index, std::string source, bool from_history) {
    auto found = std::find(recent.begin(), recent.end(), source);
    if (found != recent.end())
        recent.erase(found);
    recent.push_back(source);
    if (recent.size() > 50)
        recent.erase(recent.begin());
    if (from_history) {
        auto position = std::find(navigation.begin(), navigation.end(), source);
        index = static_cast<size_t>(position - navigation.begin());
    } else {
        navigation = recent;
        index = navigation.size() - 1;
    }
}

#endif
