// The few things the compiler needs from the operating system.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace j73::platform {

/// Makes standard output and standard error byte streams: no translation of line ends.
void binaryStandardStreams();
/// The bytes of a file, if it can be read.
std::optional<std::string> readFile(const std::string& path);
bool fileExists(const std::string& path);
bool writeFile(const std::string& path, const std::string& text);
/// The last component of a path.
std::string fileName(const std::string& path);
/// The directory that holds the running program.
std::string programDirectory();
/// A new directory for temporary files.
std::string temporaryDirectory();
void removeDirectory(const std::string& path);
/// Runs a program with arguments and waits for it; its exit status, or -1 if it did not start.
int run(const std::vector<std::string>& command);
/// The suffix of the name of an executable file.
const char* executableSuffix();

}  // namespace j73::platform
