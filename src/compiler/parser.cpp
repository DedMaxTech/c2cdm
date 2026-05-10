#include "parser.hpp"

namespace c2cdm {

Parser::Parser(TypeArena& types, std::vector<Token> tokens)
    : types_(types), tokens_(std::move(tokens)) {}

const Token& Parser::peek(int offset) const {
    int raw = static_cast<int>(index_) + offset;
    if (raw <= 0) {
        return tokens_.front();
    }
    std::size_t idx = static_cast<std::size_t>(raw);
    if (idx >= tokens_.size()) {
        return tokens_.back();
    }
    return tokens_[idx];
}

const Token& Parser::previous() const {
    if (index_ == 0) {
        return tokens_.front();
    }
    return tokens_[index_ - 1];
}

bool Parser::is(TokenKind kind) const {
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) {
    if (!is(kind)) {
        return false;
    }
    ++index_;
    return true;
}

const Token& Parser::expect(TokenKind kind, const std::string& what) {
    if (!is(kind)) {
        fail(peek().location, "Expected " + what + ", found " + tokenKindName(peek().kind));
    }
    return tokens_[index_++];
}

bool Parser::isTypeSpecifier(TokenKind kind) const {
    return kind == TokenKind::KwInt || kind == TokenKind::KwChar || kind == TokenKind::KwVoid;
}

TypePtr Parser::parseBaseType() {
    const Token& token = peek();
    if (match(TokenKind::KwInt)) {
        return types_.intType();
    }
    if (match(TokenKind::KwChar)) {
        return types_.charType();
    }
    if (match(TokenKind::KwVoid)) {
        return types_.voidType();
    }
    fail(token.location, "Expected type specifier");
}

TypePtr Parser::parseTypeName() {
    // Type name нужен в sizeof(type); имена переменных здесь не разбираются
    TypePtr base = parseBaseType();
    int pointerDepth = 0;
    while (match(TokenKind::Star)) {
        ++pointerDepth;
    }
    TypePtr result = base;
    for (int i = 0; i < pointerDepth; ++i) {
        result = types_.pointerTo(result);
    }
    return result;
}

// Объявитель разбирает имя, указатели, массивы и прототипы функций
Parser::ParsedDeclarator Parser::parseDeclarator(bool allowFunction, bool allowUnnamed, bool parameterContext) {
    ParsedDeclarator decl;
    while (match(TokenKind::Star)) {
        ++decl.pointerDepth;
    }

    if (is(TokenKind::Identifier)) {
        decl.name = peek().text;
        decl.location = peek().location;
        ++index_;
    } else if (!allowUnnamed) {
        fail(peek().location, "Expected declarator name");
    } else {
        decl.location = peek().location;
    }

    if (allowFunction && match(TokenKind::LParen)) {
        decl.isFunction = true;
        if (!is(TokenKind::RParen)) {
            if (is(TokenKind::KwVoid) && peek(1).kind == TokenKind::RParen) {
                ++index_;
            } else {
                do {
                    TypePtr paramBase = parseBaseType();
                    ParsedDeclarator paramDecl = parseDeclarator(false, true, true);
                    TypePtr paramType = applyDeclarator(paramBase, paramDecl, true);
                    decl.params.emplace_back(paramType, paramDecl.name);
                } while (match(TokenKind::Comma));
            }
        }
        expect(TokenKind::RParen, "')'");
    }

    while (match(TokenKind::LBracket)) {
        std::optional<int64_t> length;
        SourceLocation loc = peek().location;
        if (!is(TokenKind::RBracket)) {
            auto expr = parseExpression();
            if (expr->kind != ExprKind::IntLiteral || !expr->isConstexpr) {
                fail(expr->location, "Array size must be a constant integer");
            }
            length = expr->constValue;
        }
        expect(TokenKind::RBracket, "']'");
        decl.arraySuffixes.emplace_back(length, loc);
    }
    (void)parameterContext;
    return decl;
}

TypePtr Parser::applyDeclarator(TypePtr baseType, const ParsedDeclarator& decl, bool parameterContext) {
    // В C синтаксис declarator наворачивает указатели/массивы вокруг базового типа
    TypePtr result = baseType;
    for (int i = 0; i < decl.pointerDepth; ++i) {
        result = types_.pointerTo(result);
    }
    for (const auto& suffix : decl.arraySuffixes) {
        std::size_t size = 0;
        bool hasLength = false;
        if (suffix.first.has_value()) {
            if (*suffix.first < 0) {
                fail(suffix.second, "Negative array size");
            }
            size = static_cast<std::size_t>(*suffix.first);
            hasLength = true;
        }
        result = types_.arrayOf(result, size, hasLength);
    }
    if (parameterContext && result->isArray()) {
        // Параметр вида int a[] фактически является int*
        result = types_.pointerTo(result->element);
    }
    if (decl.isFunction) {
        std::vector<TypePtr> params;
        for (const auto& param : decl.params) {
            params.push_back(param.first);
        }
        result = types_.functionOf(result, params);
    }
    return result;
}

std::unique_ptr<VarDecl> Parser::makeVarDecl(TypePtr baseType, ParsedDeclarator declarator, bool isGlobal) {
    auto var = std::make_unique<VarDecl>(declarator.location, declarator.name);
    var->type = applyDeclarator(baseType, declarator, false);
    var->isGlobal = isGlobal;
    if (match(TokenKind::Assign)) {
        var->initializer = parseInitializer();
    }
    return var;
}

std::vector<std::unique_ptr<VarDecl>> Parser::parseVarDeclList(TypePtr baseType, bool isGlobal) {
    std::vector<std::unique_ptr<VarDecl>> decls;
    do {
        ParsedDeclarator declarator = parseDeclarator(false);
        decls.push_back(makeVarDecl(baseType, declarator, isGlobal));
    } while (match(TokenKind::Comma));
    expect(TokenKind::Semicolon, "';'");
    return decls;
}

std::unique_ptr<Initializer> Parser::parseInitializer() {
    // Инициализаторы бывают scalar expression, string literal или { ... } list
    if (is(TokenKind::StringLiteral)) {
        const Token token = expect(TokenKind::StringLiteral, "string literal");
        return std::make_unique<StringInitializer>(token.location, token.text);
    }
    if (match(TokenKind::LBrace)) {
        auto init = std::make_unique<ListInitializer>(previous().location);
        if (!is(TokenKind::RBrace)) {
            do {
                init->items.push_back(parseInitializer());
            } while (match(TokenKind::Comma) && !is(TokenKind::RBrace));
        }
        expect(TokenKind::RBrace, "'}'");
        return init;
    }
    auto expr = parseExpression();
    return std::make_unique<ExprInitializer>(expr->location, std::move(expr));
}

std::vector<std::unique_ptr<Decl>> Parser::parseTopLevelDecls() {
    // На верхнем уровне одна конструкция может дать функцию или список глобальных переменных
    TypePtr baseType = parseBaseType();
    ParsedDeclarator declarator = parseDeclarator(true);
    if (declarator.isFunction) {
        auto fn = std::make_unique<FunctionDecl>(declarator.location, declarator.name);
        fn->type = applyDeclarator(baseType, declarator, false);
        for (const auto& param : declarator.params) {
            auto paramDecl = std::make_unique<VarDecl>(declarator.location, param.second);
            paramDecl->type = param.first;
            paramDecl->isParameter = true;
            fn->params.push_back(std::move(paramDecl));
        }
        if (match(TokenKind::Semicolon)) {
            fn->isPrototype = true;
            std::vector<std::unique_ptr<Decl>> out;
            out.push_back(std::move(fn));
            return out;
        }
        fn->body = parseBlock();
        std::vector<std::unique_ptr<Decl>> out;
        out.push_back(std::move(fn));
        return out;
    }
    std::vector<std::unique_ptr<Decl>> decls;
    auto first = std::make_unique<VarDecl>(declarator.location, declarator.name);
    first->type = applyDeclarator(baseType, declarator, false);
    first->isGlobal = true;
    if (match(TokenKind::Assign)) {
        first->initializer = parseInitializer();
    }
    decls.push_back(std::move(first));
    while (match(TokenKind::Comma)) {
        ParsedDeclarator next = parseDeclarator(false);
        auto var = std::make_unique<VarDecl>(next.location, next.name);
        var->type = applyDeclarator(baseType, next, false);
        var->isGlobal = true;
        if (match(TokenKind::Assign)) {
            var->initializer = parseInitializer();
        }
        decls.push_back(std::move(var));
    }
    expect(TokenKind::Semicolon, "';'");
    return decls;
}

TranslationUnit Parser::parseTranslationUnit() {
    TranslationUnit unit;
    while (!is(TokenKind::End)) {
        auto group = parseTopLevelDecls();
        for (auto& decl : group) {
            unit.decls.push_back(std::move(decl));
        }
    }
    return unit;
}

std::unique_ptr<BlockStmt> Parser::parseBlock() {
    SourceLocation location = expect(TokenKind::LBrace, "'{'").location;
    auto block = std::make_unique<BlockStmt>(location);
    while (!is(TokenKind::RBrace)) {
        block->items.push_back(parseStatement());
    }
    expect(TokenKind::RBrace, "'}'");
    return block;
}

std::unique_ptr<DeclStmt> Parser::parseDeclStatement() {
    SourceLocation location = peek().location;
    TypePtr baseType = parseBaseType();
    auto stmt = std::make_unique<DeclStmt>(location);
    do {
        ParsedDeclarator declarator = parseDeclarator(false);
        stmt->decls.push_back(makeVarDecl(baseType, declarator, false));
    } while (match(TokenKind::Comma));
    expect(TokenKind::Semicolon, "';'");
    return stmt;
}

std::unique_ptr<Stmt> Parser::parseForInit() {
    // В init части for разрешены и объявления, и обычные выражения
    if (is(TokenKind::Semicolon)) {
        expect(TokenKind::Semicolon, "';'");
        return nullptr;
    }
    if (isTypeSpecifier(peek().kind)) {
        return parseDeclStatement();
    }
    auto expr = parseExpression();
    expect(TokenKind::Semicolon, "';'");
    return std::make_unique<ExprStmt>(expr->location, std::move(expr));
}

std::unique_ptr<Stmt> Parser::parseStatement() {
    // Statement parser выбирает форму по первому токену
    if (is(TokenKind::LBrace)) {
        return parseBlock();
    }
    if (isTypeSpecifier(peek().kind)) {
        return parseDeclStatement();
    }
    if (match(TokenKind::KwIf)) {
        auto stmt = std::make_unique<IfStmt>(previous().location);
        expect(TokenKind::LParen, "'('");
        stmt->condition = parseExpression();
        expect(TokenKind::RParen, "')'");
        stmt->thenStmt = parseStatement();
        if (match(TokenKind::KwElse)) {
            stmt->elseStmt = parseStatement();
        }
        return stmt;
    }
    if (match(TokenKind::KwWhile)) {
        auto stmt = std::make_unique<WhileStmt>(previous().location);
        expect(TokenKind::LParen, "'('");
        stmt->condition = parseExpression();
        expect(TokenKind::RParen, "')'");
        stmt->body = parseStatement();
        return stmt;
    }
    if (match(TokenKind::KwFor)) {
        auto stmt = std::make_unique<ForStmt>(previous().location);
        expect(TokenKind::LParen, "'('");
        stmt->init = parseForInit();
        if (!is(TokenKind::Semicolon)) {
            stmt->condition = parseExpression();
        }
        expect(TokenKind::Semicolon, "';'");
        if (!is(TokenKind::RParen)) {
            stmt->step = parseExpression();
        }
        expect(TokenKind::RParen, "')'");
        stmt->body = parseStatement();
        return stmt;
    }
    if (match(TokenKind::KwReturn)) {
        std::unique_ptr<Expr> value;
        if (!is(TokenKind::Semicolon)) {
            value = parseExpression();
        }
        SourceLocation location = previous().location;
        expect(TokenKind::Semicolon, "';'");
        return std::make_unique<ReturnStmt>(location, std::move(value));
    }
    if (match(TokenKind::KwBreak)) {
        SourceLocation location = previous().location;
        expect(TokenKind::Semicolon, "';'");
        return std::make_unique<BreakStmt>(location);
    }
    if (match(TokenKind::KwContinue)) {
        SourceLocation location = previous().location;
        expect(TokenKind::Semicolon, "';'");
        return std::make_unique<ContinueStmt>(location);
    }
    if (match(TokenKind::Semicolon)) {
        return std::make_unique<BlockStmt>(previous().location);
    }
    auto expr = parseExpression();
    expect(TokenKind::Semicolon, "';'");
    return std::make_unique<ExprStmt>(expr->location, std::move(expr));
}

BinaryOp Parser::tokenToBinaryOp(TokenKind kind) const {
    switch (kind) {
    case TokenKind::Plus: return BinaryOp::Add;
    case TokenKind::Minus: return BinaryOp::Sub;
    case TokenKind::Star: return BinaryOp::Mul;
    case TokenKind::Slash: return BinaryOp::Div;
    case TokenKind::Percent: return BinaryOp::Mod;
    case TokenKind::Shl: return BinaryOp::Shl;
    case TokenKind::Shr: return BinaryOp::Shr;
    case TokenKind::Lt: return BinaryOp::Lt;
    case TokenKind::Le: return BinaryOp::Le;
    case TokenKind::Gt: return BinaryOp::Gt;
    case TokenKind::Ge: return BinaryOp::Ge;
    case TokenKind::Eq: return BinaryOp::Eq;
    case TokenKind::Ne: return BinaryOp::Ne;
    case TokenKind::Amp: return BinaryOp::BitAnd;
    case TokenKind::Caret: return BinaryOp::BitXor;
    case TokenKind::Pipe: return BinaryOp::BitOr;
    case TokenKind::AndAnd: return BinaryOp::LogicalAnd;
    case TokenKind::OrOr: return BinaryOp::LogicalOr;
    case TokenKind::Assign: return BinaryOp::Assign;
    case TokenKind::PlusAssign: return BinaryOp::AddAssign;
    case TokenKind::MinusAssign: return BinaryOp::SubAssign;
    case TokenKind::MulAssign: return BinaryOp::MulAssign;
    case TokenKind::DivAssign: return BinaryOp::DivAssign;
    case TokenKind::ModAssign: return BinaryOp::ModAssign;
    case TokenKind::ShlAssign: return BinaryOp::ShlAssign;
    case TokenKind::ShrAssign: return BinaryOp::ShrAssign;
    case TokenKind::AndAssign: return BinaryOp::AndAssign;
    case TokenKind::XorAssign: return BinaryOp::XorAssign;
    case TokenKind::OrAssign: return BinaryOp::OrAssign;
    default:
        fail(peek().location, "Unsupported binary operator");
    }
}

std::unique_ptr<Expr> Parser::parseExpression() {
    return parseAssignment();
}

// Выражения разбираются слоями: от самого низкого приоритета к самому высокому
std::unique_ptr<Expr> Parser::parseAssignment() {
    // Assignment правоассоциативен: a = b = c
    auto left = parseLogicalOr();
    switch (peek().kind) {
    case TokenKind::Assign:
    case TokenKind::PlusAssign:
    case TokenKind::MinusAssign:
    case TokenKind::MulAssign:
    case TokenKind::DivAssign:
    case TokenKind::ModAssign:
    case TokenKind::ShlAssign:
    case TokenKind::ShrAssign:
    case TokenKind::AndAssign:
    case TokenKind::XorAssign:
    case TokenKind::OrAssign: {
        Token token = peek();
        ++index_;
        auto right = parseAssignment();
        return std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(left), std::move(right));
    }
    default:
        return left;
    }
}

std::unique_ptr<Expr> Parser::parseLogicalOr() {
    auto expr = parseLogicalAnd();
    while (match(TokenKind::OrOr)) {
        Token token = previous();
        auto right = parseLogicalAnd();
        expr = std::make_unique<BinaryExpr>(token.location, BinaryOp::LogicalOr, std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseLogicalAnd() {
    auto expr = parseBitwiseOr();
    while (match(TokenKind::AndAnd)) {
        Token token = previous();
        auto right = parseBitwiseOr();
        expr = std::make_unique<BinaryExpr>(token.location, BinaryOp::LogicalAnd, std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseBitwiseOr() {
    auto expr = parseBitwiseXor();
    while (match(TokenKind::Pipe)) {
        Token token = previous();
        auto right = parseBitwiseXor();
        expr = std::make_unique<BinaryExpr>(token.location, BinaryOp::BitOr, std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseBitwiseXor() {
    auto expr = parseBitwiseAnd();
    while (match(TokenKind::Caret)) {
        Token token = previous();
        auto right = parseBitwiseAnd();
        expr = std::make_unique<BinaryExpr>(token.location, BinaryOp::BitXor, std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseBitwiseAnd() {
    auto expr = parseEquality();
    while (match(TokenKind::Amp)) {
        Token token = previous();
        auto right = parseEquality();
        expr = std::make_unique<BinaryExpr>(token.location, BinaryOp::BitAnd, std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseEquality() {
    auto expr = parseRelational();
    while (is(TokenKind::Eq) || is(TokenKind::Ne)) {
        Token token = peek();
        ++index_;
        auto right = parseRelational();
        expr = std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseRelational() {
    auto expr = parseShift();
    while (is(TokenKind::Lt) || is(TokenKind::Le) || is(TokenKind::Gt) || is(TokenKind::Ge)) {
        Token token = peek();
        ++index_;
        auto right = parseShift();
        expr = std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseShift() {
    auto expr = parseAdditive();
    while (is(TokenKind::Shl) || is(TokenKind::Shr)) {
        Token token = peek();
        ++index_;
        auto right = parseAdditive();
        expr = std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseAdditive() {
    auto expr = parseMultiplicative();
    while (is(TokenKind::Plus) || is(TokenKind::Minus)) {
        Token token = peek();
        ++index_;
        auto right = parseMultiplicative();
        expr = std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseMultiplicative() {
    auto expr = parseUnary();
    while (is(TokenKind::Star) || is(TokenKind::Slash) || is(TokenKind::Percent)) {
        Token token = peek();
        ++index_;
        auto right = parseUnary();
        expr = std::make_unique<BinaryExpr>(token.location, tokenToBinaryOp(token.kind), std::move(expr), std::move(right));
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parseUnary() {
    Token token = peek();
    if (match(TokenKind::Plus)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::Plus, parseUnary());
    }
    if (match(TokenKind::Minus)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::Minus, parseUnary());
    }
    if (match(TokenKind::Tilde)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::BitNot, parseUnary());
    }
    if (match(TokenKind::Bang)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::LogicalNot, parseUnary());
    }
    if (match(TokenKind::Amp)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::AddressOf, parseUnary());
    }
    if (match(TokenKind::Star)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::Dereference, parseUnary());
    }
    if (match(TokenKind::PlusPlus)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::PreInc, parseUnary());
    }
    if (match(TokenKind::MinusMinus)) {
        return std::make_unique<UnaryExpr>(token.location, UnaryOp::PreDec, parseUnary());
    }
    if (match(TokenKind::KwSizeof)) {
        SourceLocation location = token.location;
        if (match(TokenKind::LParen) && isTypeSpecifier(peek().kind)) {
            TypePtr ty = parseTypeName();
            expect(TokenKind::RParen, "')'");
            return std::make_unique<SizeofTypeExpr>(location, ty);
        }
        if (is(TokenKind::LParen)) {
            ++index_;
            auto expr = parseExpression();
            expect(TokenKind::RParen, "')'");
            return std::make_unique<SizeofExprExpr>(location, std::move(expr));
        }
        return std::make_unique<SizeofExprExpr>(location, parseUnary());
    }
    return parsePostfix();
}

std::unique_ptr<Expr> Parser::parsePostfix() {
    // Postfix-операторы цепляются слева направо: f()[i]++
    auto expr = parsePrimary();
    while (true) {
        if (match(TokenKind::LParen)) {
            auto call = std::make_unique<CallExpr>(expr->location, std::move(expr));
            if (!is(TokenKind::RParen)) {
                do {
                    call->args.push_back(parseExpression());
                } while (match(TokenKind::Comma));
            }
            expect(TokenKind::RParen, "')'");
            expr = std::move(call);
            continue;
        }
        if (match(TokenKind::LBracket)) {
            SourceLocation location = previous().location;
            auto index = parseExpression();
            expect(TokenKind::RBracket, "']'");
            expr = std::make_unique<IndexExpr>(location, std::move(expr), std::move(index));
            continue;
        }
        if (match(TokenKind::PlusPlus)) {
            expr = std::make_unique<UnaryExpr>(previous().location, UnaryOp::PostInc, std::move(expr));
            continue;
        }
        if (match(TokenKind::MinusMinus)) {
            expr = std::make_unique<UnaryExpr>(previous().location, UnaryOp::PostDec, std::move(expr));
            continue;
        }
        break;
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parsePrimary() {
    // Primary - нижний слой выражений: литералы, имена и скобки
    Token token = peek();
    if (match(TokenKind::Number)) {
        auto expr = std::make_unique<IntLiteralExpr>(token.location, token.intValue);
        expr->isConstexpr = true;
        expr->constValue = token.intValue;
        return expr;
    }
    if (match(TokenKind::CharLiteral)) {
        auto expr = std::make_unique<IntLiteralExpr>(token.location, token.intValue);
        expr->isConstexpr = true;
        expr->constValue = token.intValue;
        return expr;
    }
    if (match(TokenKind::StringLiteral)) {
        return std::make_unique<StringLiteralExpr>(token.location, token.text);
    }
    if (match(TokenKind::Identifier)) {
        return std::make_unique<NameExpr>(token.location, token.text);
    }
    if (match(TokenKind::LParen)) {
        auto expr = parseExpression();
        expect(TokenKind::RParen, "')'");
        return expr;
    }
    fail(token.location, "Expected expression");
}

}  // namespace c2cdm
