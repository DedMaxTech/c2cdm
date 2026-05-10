#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace c2cdm {

// Позиция в исходнике для понятных сообщений об ошибках
struct SourceLocation {
    std::string file;
    int line = 1;
    int column = 1;
};

// Ошибки компиляции хранят позицию в исходном файле
class CompileError : public std::runtime_error {
public:
    CompileError(SourceLocation location, const std::string& message)
        : std::runtime_error(message), location_(std::move(location)) {}

    const SourceLocation& location() const {
        return location_;
    }

private:
    SourceLocation location_;
};

[[noreturn]] inline void fail(const SourceLocation& location, const std::string& message) {
    throw CompileError(location, message);
}

inline std::string readTextFile(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Unable to open input file: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

inline void writeTextFile(const std::string& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Unable to open output file: " + path);
    }
    output << content;
}

inline bool isIdentifierStart(char ch) {
    return std::isalpha(static_cast<unsigned char>(ch)) || ch == '_';
}

inline bool isIdentifierChar(char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
}

inline std::string escapeAsmByte(int value) {
    std::ostringstream out;
    out << value;
    return out.str();
}

}  // namespace c2cdm
