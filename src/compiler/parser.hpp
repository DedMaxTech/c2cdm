#pragma once

#include "ast.hpp"
#include "lexer.hpp"

namespace c2cdm {

class Parser {
public:
    Parser(TypeArena& types, std::vector<Token> tokens);

    // Строит AST для одного входного файла
    TranslationUnit parseTranslationUnit();

private:
    struct ParsedDeclarator {
        std::string name;
        SourceLocation location;
        int pointerDepth = 0;
        bool isFunction = false;
        std::vector<std::pair<std::optional<int64_t>, SourceLocation>> arraySuffixes;
        std::vector<std::pair<TypePtr, std::string>> params;
    };

    const Token& peek(int offset = 0) const;
    const Token& previous() const;
    bool is(TokenKind kind) const;
    bool match(TokenKind kind);
    const Token& expect(TokenKind kind, const std::string& what);
    bool isTypeSpecifier(TokenKind kind) const;

    TypePtr parseBaseType();
    TypePtr parseTypeName();
    ParsedDeclarator parseDeclarator(bool allowFunction, bool allowUnnamed = false, bool parameterContext = false);
    TypePtr applyDeclarator(TypePtr baseType, const ParsedDeclarator& decl, bool parameterContext = false);

    std::vector<std::unique_ptr<Decl>> parseTopLevelDecls();
    std::vector<std::unique_ptr<VarDecl>> parseVarDeclList(TypePtr baseType, bool isGlobal);
    std::unique_ptr<VarDecl> makeVarDecl(TypePtr baseType, ParsedDeclarator declarator, bool isGlobal);
    std::unique_ptr<Initializer> parseInitializer();
    std::unique_ptr<Stmt> parseStatement();
    std::unique_ptr<BlockStmt> parseBlock();
    std::unique_ptr<DeclStmt> parseDeclStatement();
    std::unique_ptr<Stmt> parseForInit();

    std::unique_ptr<Expr> parseExpression();
    std::unique_ptr<Expr> parseAssignment();
    std::unique_ptr<Expr> parseLogicalOr();
    std::unique_ptr<Expr> parseLogicalAnd();
    std::unique_ptr<Expr> parseBitwiseOr();
    std::unique_ptr<Expr> parseBitwiseXor();
    std::unique_ptr<Expr> parseBitwiseAnd();
    std::unique_ptr<Expr> parseEquality();
    std::unique_ptr<Expr> parseRelational();
    std::unique_ptr<Expr> parseShift();
    std::unique_ptr<Expr> parseAdditive();
    std::unique_ptr<Expr> parseMultiplicative();
    std::unique_ptr<Expr> parseUnary();
    std::unique_ptr<Expr> parsePostfix();
    std::unique_ptr<Expr> parsePrimary();

    BinaryOp tokenToBinaryOp(TokenKind kind) const;

    TypeArena& types_;
    std::vector<Token> tokens_;
    std::size_t index_ = 0;
};

}  // namespace c2cdm
