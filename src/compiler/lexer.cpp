#include "lexer.hpp"

namespace c2cdm {

Lexer::Lexer(std::string file, std::string source)
    : file_(std::move(file)), source_(std::move(source)) {}

char Lexer::peek(int offset) const {
    const std::size_t pos = index_ + static_cast<std::size_t>(offset);
    if (pos >= source_.size()) {
        return '\0';
    }
    return source_[pos];
}

char Lexer::take() {
    char ch = peek();
    if (ch == '\0') {
        return ch;
    }
    ++index_;
    if (ch == '\n') {
        ++line_;
        column_ = 1;
    } else {
        ++column_;
    }
    return ch;
}

bool Lexer::match(char expected) {
    if (peek() != expected) {
        return false;
    }
    take();
    return true;
}

bool Lexer::matchString(const std::string& text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (peek(static_cast<int>(i)) != text[i]) {
            return false;
        }
    }
    for (char ignored : text) {
        (void)ignored;
        take();
    }
    return true;
}

SourceLocation Lexer::location() const {
    return SourceLocation{file_, line_, column_};
}

int64_t Lexer::parseEscape(char ch) {
    switch (ch) {
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    case '\\':
        return '\\';
    case '\'':
        return '\'';
    case '"':
        return '"';
    case '0':
        return '\0';
    default:
        return static_cast<unsigned char>(ch);
    }
}

void Lexer::skipWhitespaceAndComments() {
    for (;;) {
        char ch = peek();
        if (std::isspace(static_cast<unsigned char>(ch))) {
            take();
            continue;
        }
        if (ch == '/' && peek(1) == '/') {
            while (peek() != '\n' && peek() != '\0') {
                take();
            }
            continue;
        }
        if (ch == '/' && peek(1) == '*') {
            take();
            take();
            while (!(peek() == '*' && peek(1) == '/')) {
                if (peek() == '\0') {
                    fail(location(), "Unterminated block comment");
                }
                take();
            }
            take();
            take();
            continue;
        }
        if (ch == '#') {
            // Строки препроцессора пропускаются; простые #define обработаны до лексера
            while (peek() != '\n' && peek() != '\0') {
                take();
            }
            continue;
        }
        break;
    }
}

Token Lexer::simple(TokenKind kind, const std::string& text) {
    Token token;
    token.kind = kind;
    token.text = text;
    token.location = location();
    for (char ignored : text) {
        (void)ignored;
        take();
    }
    return token;
}

Token Lexer::compound(TokenKind kind, const std::string& text) {
    Token token;
    token.kind = kind;
    token.text = text;
    token.location = location();
    if (!matchString(text)) {
        fail(token.location, "Internal lexer error while matching token " + text);
    }
    return token;
}

Token Lexer::lexIdentifierOrKeyword() {
    Token token;
    token.location = location();
    while (isIdentifierChar(peek())) {
        token.text.push_back(take());
    }
    // В языке оставлены только ключевые слова, которые реально поддерживает компилятор
    static const std::unordered_map<std::string, TokenKind> keywords = {
        {"int", TokenKind::KwInt},         {"char", TokenKind::KwChar},
        {"void", TokenKind::KwVoid},       {"if", TokenKind::KwIf},
        {"else", TokenKind::KwElse},       {"while", TokenKind::KwWhile},
        {"for", TokenKind::KwFor},         {"return", TokenKind::KwReturn},
        {"break", TokenKind::KwBreak},     {"continue", TokenKind::KwContinue},
        {"sizeof", TokenKind::KwSizeof},
    };
    auto it = keywords.find(token.text);
    token.kind = (it == keywords.end()) ? TokenKind::Identifier : it->second;
    return token;
}

Token Lexer::lexNumber() {
    Token token;
    token.location = location();
    int base = 10;
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
        token.text.push_back(take());
        token.text.push_back(take());
        base = 16;
        while (std::isxdigit(static_cast<unsigned char>(peek()))) {
            token.text.push_back(take());
        }
    } else {
        while (std::isdigit(static_cast<unsigned char>(peek()))) {
            token.text.push_back(take());
        }
    }
    token.kind = TokenKind::Number;
    token.intValue = std::stoll(token.text, nullptr, base);
    return token;
}

Token Lexer::lexString() {
    Token token;
    token.kind = TokenKind::StringLiteral;
    token.location = location();
    take();
    // Escape-последовательности сразу превращаются в байты для прямой эмиссии в asm
    while (peek() != '"') {
        if (peek() == '\0' || peek() == '\n') {
            fail(token.location, "Unterminated string literal");
        }
        char ch = take();
        if (ch == '\\') {
            token.text.push_back(static_cast<char>(parseEscape(take())));
        } else {
            token.text.push_back(ch);
        }
    }
    take();
    return token;
}

Token Lexer::lexChar() {
    Token token;
    token.kind = TokenKind::CharLiteral;
    token.location = location();
    take();
    if (peek() == '\0' || peek() == '\n') {
        fail(token.location, "Unterminated character literal");
    }
    char ch = take();
    int64_t value = 0;
    if (ch == '\\') {
        value = parseEscape(take());
    } else {
        value = static_cast<unsigned char>(ch);
    }
    if (!match('\'')) {
        fail(token.location, "Unterminated character literal");
    }
    token.intValue = value;
    token.text = std::string(1, static_cast<char>(value));
    return token;
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> tokens;
    while (true) {
        skipWhitespaceAndComments();
        char ch = peek();
        if (ch == '\0') {
            Token end;
            end.kind = TokenKind::End;
            end.location = location();
            tokens.push_back(std::move(end));
            break;
        }
        if (isIdentifierStart(ch)) {
            tokens.push_back(lexIdentifierOrKeyword());
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            tokens.push_back(lexNumber());
            continue;
        }
        if (ch == '"') {
            tokens.push_back(lexString());
            continue;
        }
        if (ch == '\'') {
            tokens.push_back(lexChar());
            continue;
        }

        if (peek() == '<' && peek(1) == '<' && peek(2) == '=') { tokens.push_back(compound(TokenKind::ShlAssign, "<<=")); continue; }
        if (peek() == '>' && peek(1) == '>' && peek(2) == '=') { tokens.push_back(compound(TokenKind::ShrAssign, ">>=")); continue; }
        if (peek() == '+' && peek(1) == '+') { tokens.push_back(compound(TokenKind::PlusPlus, "++")); continue; }
        if (peek() == '-' && peek(1) == '-') { tokens.push_back(compound(TokenKind::MinusMinus, "--")); continue; }
        if (peek() == '+' && peek(1) == '=') { tokens.push_back(compound(TokenKind::PlusAssign, "+=")); continue; }
        if (peek() == '-' && peek(1) == '=') { tokens.push_back(compound(TokenKind::MinusAssign, "-=")); continue; }
        if (peek() == '*' && peek(1) == '=') { tokens.push_back(compound(TokenKind::MulAssign, "*=")); continue; }
        if (peek() == '/' && peek(1) == '=') { tokens.push_back(compound(TokenKind::DivAssign, "/=")); continue; }
        if (peek() == '%' && peek(1) == '=') { tokens.push_back(compound(TokenKind::ModAssign, "%=")); continue; }
        if (peek() == '&' && peek(1) == '=') { tokens.push_back(compound(TokenKind::AndAssign, "&=")); continue; }
        if (peek() == '|' && peek(1) == '=') { tokens.push_back(compound(TokenKind::OrAssign, "|=")); continue; }
        if (peek() == '^' && peek(1) == '=') { tokens.push_back(compound(TokenKind::XorAssign, "^=")); continue; }
        if (peek() == '&' && peek(1) == '&') { tokens.push_back(compound(TokenKind::AndAnd, "&&")); continue; }
        if (peek() == '|' && peek(1) == '|') { tokens.push_back(compound(TokenKind::OrOr, "||")); continue; }
        if (peek() == '<' && peek(1) == '<') { tokens.push_back(compound(TokenKind::Shl, "<<")); continue; }
        if (peek() == '>' && peek(1) == '>') { tokens.push_back(compound(TokenKind::Shr, ">>")); continue; }
        if (peek() == '<' && peek(1) == '=') { tokens.push_back(compound(TokenKind::Le, "<=")); continue; }
        if (peek() == '>' && peek(1) == '=') { tokens.push_back(compound(TokenKind::Ge, ">=")); continue; }
        if (peek() == '=' && peek(1) == '=') { tokens.push_back(compound(TokenKind::Eq, "==")); continue; }
        if (peek() == '!' && peek(1) == '=') { tokens.push_back(compound(TokenKind::Ne, "!=")); continue; }

        switch (ch) {
        case '(': tokens.push_back(simple(TokenKind::LParen, "(")); break;
        case ')': tokens.push_back(simple(TokenKind::RParen, ")")); break;
        case '{': tokens.push_back(simple(TokenKind::LBrace, "{")); break;
        case '}': tokens.push_back(simple(TokenKind::RBrace, "}")); break;
        case '[': tokens.push_back(simple(TokenKind::LBracket, "[")); break;
        case ']': tokens.push_back(simple(TokenKind::RBracket, "]")); break;
        case ';': tokens.push_back(simple(TokenKind::Semicolon, ";")); break;
        case ',': tokens.push_back(simple(TokenKind::Comma, ",")); break;
        case '=': tokens.push_back(simple(TokenKind::Assign, "=")); break;
        case '+': tokens.push_back(simple(TokenKind::Plus, "+")); break;
        case '-': tokens.push_back(simple(TokenKind::Minus, "-")); break;
        case '*': tokens.push_back(simple(TokenKind::Star, "*")); break;
        case '/': tokens.push_back(simple(TokenKind::Slash, "/")); break;
        case '%': tokens.push_back(simple(TokenKind::Percent, "%")); break;
        case '&': tokens.push_back(simple(TokenKind::Amp, "&")); break;
        case '|': tokens.push_back(simple(TokenKind::Pipe, "|")); break;
        case '^': tokens.push_back(simple(TokenKind::Caret, "^")); break;
        case '~': tokens.push_back(simple(TokenKind::Tilde, "~")); break;
        case '!': tokens.push_back(simple(TokenKind::Bang, "!")); break;
        case '<': tokens.push_back(simple(TokenKind::Lt, "<")); break;
        case '>': tokens.push_back(simple(TokenKind::Gt, ">")); break;
        default:
            fail(location(), std::string("Unexpected character: ") + ch);
        }
    }
    return tokens;
}

std::string tokenKindName(TokenKind kind) {
    switch (kind) {
    case TokenKind::End: return "end of file";
    case TokenKind::Identifier: return "identifier";
    case TokenKind::Number: return "number";
    case TokenKind::CharLiteral: return "character literal";
    case TokenKind::StringLiteral: return "string literal";
    case TokenKind::KwInt: return "int";
    case TokenKind::KwChar: return "char";
    case TokenKind::KwVoid: return "void";
    case TokenKind::KwIf: return "if";
    case TokenKind::KwElse: return "else";
    case TokenKind::KwWhile: return "while";
    case TokenKind::KwFor: return "for";
    case TokenKind::KwReturn: return "return";
    case TokenKind::KwBreak: return "break";
    case TokenKind::KwContinue: return "continue";
    case TokenKind::KwSizeof: return "sizeof";
    case TokenKind::LParen: return "(";
    case TokenKind::RParen: return ")";
    case TokenKind::LBrace: return "{";
    case TokenKind::RBrace: return "}";
    case TokenKind::LBracket: return "[";
    case TokenKind::RBracket: return "]";
    case TokenKind::Semicolon: return ";";
    case TokenKind::Comma: return ",";
    case TokenKind::Assign: return "=";
    case TokenKind::Plus: return "+";
    case TokenKind::Minus: return "-";
    case TokenKind::Star: return "*";
    case TokenKind::Slash: return "/";
    case TokenKind::Percent: return "%";
    case TokenKind::Amp: return "&";
    case TokenKind::Pipe: return "|";
    case TokenKind::Caret: return "^";
    case TokenKind::Tilde: return "~";
    case TokenKind::Bang: return "!";
    case TokenKind::Lt: return "<";
    case TokenKind::Gt: return ">";
    case TokenKind::Le: return "<=";
    case TokenKind::Ge: return ">=";
    case TokenKind::Eq: return "==";
    case TokenKind::Ne: return "!=";
    case TokenKind::AndAnd: return "&&";
    case TokenKind::OrOr: return "||";
    case TokenKind::Shl: return "<<";
    case TokenKind::Shr: return ">>";
    case TokenKind::PlusPlus: return "++";
    case TokenKind::MinusMinus: return "--";
    case TokenKind::PlusAssign: return "+=";
    case TokenKind::MinusAssign: return "-=";
    case TokenKind::MulAssign: return "*=";
    case TokenKind::DivAssign: return "/=";
    case TokenKind::ModAssign: return "%=";
    case TokenKind::AndAssign: return "&=";
    case TokenKind::OrAssign: return "|=";
    case TokenKind::XorAssign: return "^=";
    case TokenKind::ShlAssign: return "<<=";
    case TokenKind::ShrAssign: return ">>=";
    }
    return "<?>";
}

}  // namespace c2cdm
