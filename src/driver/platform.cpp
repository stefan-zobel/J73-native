#include "driver/platform.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace j73::platform {

void binaryStandardStreams() {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
}

std::optional<std::string> readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool writeFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    return static_cast<bool>(out << text);
}

std::string fileName(const std::string& path) {
    size_t i = path.find_last_of("/\\");
    return i == std::string::npos ? path : path.substr(i + 1);
}

bool fileExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

std::string programDirectory() {
    std::error_code ec;
#ifdef _WIN32
    char* path = nullptr;
    if (_get_pgmptr(&path) == 0 && path != nullptr) {
        return std::filesystem::path(path).parent_path().string();
    }
    return ".";
#else
    std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::string(".") : p.parent_path().string();
#endif
}

std::string temporaryDirectory() {
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        base = ".";
    }
#ifdef _WIN32
    int pid = _getpid();
#else
    int pid = static_cast<int>(getpid());
#endif
    for (int n = 0;; n++) {
        std::filesystem::path p = base / ("j73n-" + std::to_string(pid) + "-" + std::to_string(n));
        if (std::filesystem::create_directory(p, ec)) {
            return p.string();
        }
        if (n > 1000) {
            return base.string();
        }
    }
}

void removeDirectory(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

int run(const std::vector<std::string>& command) {
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _WIN32
    std::vector<std::string> quoted;
    for (const std::string& a : command) {
        // an argument with blanks or quotation marks is quoted for the program that receives it
        std::string q = "\"";
        for (char c : a) {
            if (c == '"') {
                q += '\\';
            }
            q += c;
        }
        quoted.push_back(q + "\"");
    }
    std::vector<const char*> argv;
    for (const std::string& a : quoted) {
        argv.push_back(a.c_str());
    }
    argv.push_back(nullptr);
    intptr_t status = _spawnvp(_P_WAIT, command[0].c_str(), argv.data());
    return static_cast<int>(status);
#else
    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        std::vector<char*> argv;
        for (const std::string& a : command) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
}

const char* executableSuffix() {
#ifdef _WIN32
    return ".exe";
#else
    return "";
#endif
}

}  // namespace j73::platform
