#pragma once

#include "codegen.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "sema.hpp"

namespace c2cdm {

class Compiler {
public:
    Compiler();

    // Компилирует один C-like файл в текст CdM-16 assembly
    std::string compileFile(const std::string& inputPath);

private:
    TypeArena types_;
    Sema sema_;
    CodeGenerator codegen_;
};

int runCompiler(int argc, char** argv);

}  // namespace c2cdm
