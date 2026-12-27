#include "parse/front_end.h"

// The texts of the supplied compools; generated from lib/ by the build.
extern const char* const j73SystemLibraryNames[];
extern const char* const j73SystemLibraryTexts[];
extern const int j73SystemLibraryCount;

namespace j73::system_library {

const std::vector<std::string>& names() {
    static const std::vector<std::string> list(j73SystemLibraryNames, j73SystemLibraryNames + j73SystemLibraryCount);
    return list;
}

std::optional<std::string> text(const std::string& fileName) {
    size_t a = fileName.find_first_not_of(" \t\r\n");
    size_t b = fileName.find_last_not_of(" \t\r\n");
    std::string name = a == std::string::npos ? "" : upper(fileName.substr(a, b - a + 1));
    if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".JOV") == 0) {
        name.resize(name.size() - 4);
    }
    for (int i = 0; i < j73SystemLibraryCount; i++) {
        if (name == j73SystemLibraryNames[i]) {
            return std::string(j73SystemLibraryTexts[i]);
        }
    }
    return std::nullopt;
}

}  // namespace j73::system_library
