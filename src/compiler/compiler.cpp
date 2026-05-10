#include "compiler.hpp"

namespace c2cdm {

namespace {

// Эти define задают адреса MMIO-регистров для встроенного ввода-вывода
void applyIoDefine(CodeGenerator::IoConfig& config, const std::string& name, int value) {
    if (name == "CDM_SCANF_STROBE") {
        config.scanfStrobe = value;
    } else if (name == "CDM_SCANF_DATA") {
        config.scanfData = value;
    } else if (name == "CDM_PRINTF_DATA") {
        config.printfData = value;
    } else if (name == "CDM_PRINTF_STROBE") {
        config.printfStrobe = value;
    }
}

std::string trim(std::string value) {
    // Убираем пробелы вокруг значения define, но не трогаем середину строки
    auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

std::string stripLineComment(const std::string& value) {
    // Для #define VALUE 10 // comment берем только часть до комментария
    std::size_t pos = value.find("//");
    return pos == std::string::npos ? value : value.substr(0, pos);
}

// Минимальная поддержка #define: только объектные макросы без аргументов
void parseObjectDefines(CodeGenerator::IoConfig& config, std::unordered_map<std::string, std::string>& macros,
                        const std::string& text) {
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        std::string trimmed = trim(line);
        const std::string prefix = "#define";
        // Поддерживается только форма "#define NAME value"
        if (trimmed.rfind(prefix, 0) != 0) {
            continue;
        }
        std::size_t pos = prefix.size();
        while (pos < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[pos]))) {
            ++pos;
        }
        std::size_t nameStart = pos;
        if (nameStart >= trimmed.size() || !isIdentifierStart(trimmed[nameStart])) {
            continue;
        }
        while (pos < trimmed.size() && isIdentifierChar(trimmed[pos])) {
            ++pos;
        }
        std::string name = trimmed.substr(nameStart, pos - nameStart);
        if (pos < trimmed.size() && trimmed[pos] == '(') {
            // Макросы с аргументами специально игнорируются
            continue;
        }
        std::string valueText = trim(stripLineComment(trimmed.substr(pos)));
        if (valueText.empty()) {
            continue;
        }
        macros[name] = valueText;
        try {
            // Некоторые define дополнительно настраивают runtime IO
            int value = static_cast<int>(std::stoll(valueText, nullptr, 0));
            applyIoDefine(config, name, value);
        } catch (...) {
        }
    }
}

// Это не полноценный препроцессор: он только заменяет известные имена вне строк и комментариев
std::string expandObjectMacros(const std::string& source, const std::unordered_map<std::string, std::string>& macros) {
    std::string out;
    out.reserve(source.size());
    for (std::size_t i = 0; i < source.size();) {
        char ch = source[i];
        if (ch == '"' || ch == '\'') {
            // Внутри строк и char literals макросы заменять нельзя
            char quote = ch;
            out.push_back(source[i++]);
            while (i < source.size()) {
                char cur = source[i++];
                out.push_back(cur);
                if (cur == '\\' && i < source.size()) {
                    out.push_back(source[i++]);
                    continue;
                }
                if (cur == quote) {
                    break;
                }
            }
            continue;
        }
        if (ch == '/' && i + 1 < source.size() && source[i + 1] == '/') {
            // Комментарии копируются как есть, чтобы не менять line/column слишком сильно
            while (i < source.size()) {
                char cur = source[i++];
                out.push_back(cur);
                if (cur == '\n') {
                    break;
                }
            }
            continue;
        }
        if (ch == '/' && i + 1 < source.size() && source[i + 1] == '*') {
            out.push_back(source[i++]);
            out.push_back(source[i++]);
            while (i < source.size()) {
                char cur = source[i++];
                out.push_back(cur);
                if (cur == '*' && i < source.size() && source[i] == '/') {
                    out.push_back(source[i++]);
                    break;
                }
            }
            continue;
        }
        if (isIdentifierStart(ch)) {
            // Меняем только полный identifier, не подстроку внутри другого имени
            std::size_t start = i;
            while (i < source.size() && isIdentifierChar(source[i])) {
                ++i;
            }
            std::string name = source.substr(start, i - start);
            auto found = macros.find(name);
            out += found == macros.end() ? name : found->second;
            continue;
        }
        out.push_back(ch);
        ++i;
    }
    return out;
}

std::string readOptionalTextFile(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

std::string directoryOf(const std::string& path) {
    // Заголовки ищем от папки исходника, а не от текущей папки запуска компилятора
    std::size_t slash = path.find_last_of("\\/");
    if (slash == std::string::npos) {
        return ".";
    }
    if (slash == 0) {
        return path.substr(0, 1);
    }
    return path.substr(0, slash);
}

std::string joinPath(const std::string& dir, const std::string& name) {
    if (dir.empty() || dir == ".") {
        return name;
    }
    char last = dir.back();
    if (last == '\\' || last == '/') {
        return dir + name;
    }
    return dir + "\\" + name;
}

bool endsWithIgnoreCase(const std::string& text, const std::string& suffix) {
    if (text.size() < suffix.size()) {
        return false;
    }
    return std::equal(suffix.rbegin(), suffix.rend(), text.rbegin(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}

std::string replaceExtension(const std::string& path, const std::string& extension) {
    std::size_t slash = path.find_last_of("\\/");
    std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return path + extension;
    }
    return path.substr(0, dot) + extension;
}

std::string shellQuote(const std::string& text) {
    std::string out = "\"";
    for (char ch : text) {
        if (ch == '"') {
            out += "\\\"";
        } else {
            out.push_back(ch);
        }
    }
    out += "\"";
    return out;
}

int assembleWithCocas(const std::string& asmPath, const std::string& imagePath) {
    std::string debugPath = replaceExtension(imagePath, ".dbg.json");
    std::string command = "cocas -t cdm16 -o " + shellQuote(imagePath) +
                          " --debug " + shellQuote(debugPath) + " " + shellQuote(asmPath);
    return std::system(command.c_str());
}

}  // namespace

Compiler::Compiler() : sema_(types_), codegen_(types_) {}

std::string Compiler::compileFile(const std::string& inputPath) {
    std::string source = readTextFile(inputPath);
    std::string sourceDir = directoryOf(inputPath);
    CodeGenerator::IoConfig ioConfig;
    std::unordered_map<std::string, std::string> numericMacros;
    // cdm.h одновременно помогает IDE и задает адреса для runtime-ввода-вывода
    // Сначала берем файл рядом с компилируемым .c, чтобы проекты можно было собирать из любой рабочей папки
    std::string localCdmHeader = readOptionalTextFile(joinPath(sourceDir, "cdm.h"));
    if (!localCdmHeader.empty()) {
        parseObjectDefines(ioConfig, numericMacros, localCdmHeader);
    } else {
        // Fallback оставлен для старых сценариев, где компилятор запускали из корня этого проекта
        parseObjectDefines(ioConfig, numericMacros, readOptionalTextFile("cdm.h"));
    }
    parseObjectDefines(ioConfig, numericMacros, source);
    codegen_.setIoConfig(ioConfig);

    // Пайплайн компиляции: лексер, парсер, семантика, генерация asm
    Lexer lexer(inputPath, expandObjectMacros(source, numericMacros));
    auto tokens = lexer.tokenize();
    Parser parser(types_, std::move(tokens));
    TranslationUnit unit = parser.parseTranslationUnit();
    sema_.analyze(unit);
    return codegen_.generate(unit);
}

int runCompiler(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: c2cdm <input.c> <output.asm|output.img>\n";
        return 1;
    }
    try {
        Compiler compiler;
        std::string inputPath = argv[1];
        std::string outputPath = argv[2];
        std::string output = compiler.compileFile(inputPath);
        if (endsWithIgnoreCase(outputPath, ".img")) {
            std::string asmPath = replaceExtension(outputPath, ".asm");
            writeTextFile(asmPath, output);
            int code = assembleWithCocas(asmPath, outputPath);
            if (code != 0) {
                std::cerr << "error: cocas failed with exit code " << code << "\n";
                return code;
            }
        } else {
            writeTextFile(outputPath, output);
        }
        return 0;
    } catch (const CompileError& error) {
        const auto& location = error.location();
        std::cerr << location.file << ":" << location.line << ":" << location.column << ": error: "
                  << error.what() << "\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}

}  // namespace c2cdm
