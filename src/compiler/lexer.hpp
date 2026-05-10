#pragma once

#include "common.hpp"

namespace c2cdm {

enum class TokenKind {
    End,
    Identifier,
    Number,
    CharLiteral,
    StringLiteral,
    KwInt,
    KwChar,
    KwVoid,
    KwIf,
    KwElse,
    KwWhile,
    KwFor,
    KwReturn,
    KwBreak,
    KwContinue,
    KwSizeof,
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Semicolon,
    Comma,
    Assign,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Amp,
    Pipe,
    Caret,
    Tilde,
    Bang,
    Lt,
    Gt,
    Le,
    Ge,
    Eq,
    Ne,
    AndAnd,
    OrOr,
    Shl,
    Shr,
    PlusPlus,
    MinusMinus,
    PlusAssign,
    MinusAssign,
    MulAssign,
    DivAssign,
    ModAssign,
    AndAssign,
    OrAssign,
    XorAssign,
    ShlAssign,
    ShrAssign,
};

struct Token {
    TokenKind kind = TokenKind::End;
    std::string text;
    SourceLocation location;
    int64_t intValue = 0;
};

class Lexer {
public:
    Lexer(std::string file, std::string source);

    // Превращает исходный текст в плоский поток токенов
    std::vector<Token> tokenize();

private:
    char peek(int offset = 0) const;
    char take();
    bool match(char expected);
    bool matchString(const std::string& text);
    void skipWhitespaceAndComments();
    Token lexIdentifierOrKeyword();
    Token lexNumber();
    Token lexString();
    Token lexChar();
    Token simple(TokenKind kind, const std::string& text);
    Token compound(TokenKind kind, const std::string& text);
    SourceLocation location() const;
    int64_t parseEscape(char ch);

    std::string file_;
    std::string source_;
    std::size_t index_ = 0;
    int line_ = 1;
    int column_ = 1;
};

std::string tokenKindName(TokenKind kind);

}  // namespace c2cdm
