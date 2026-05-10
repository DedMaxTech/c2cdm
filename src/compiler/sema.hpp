#pragma once

#include "ast.hpp"

namespace c2cdm {

class Sema {
public:
    explicit Sema(TypeArena& types);

    // Проверяет объявления и проставляет итоговые типы в AST
    void analyze(TranslationUnit& unit);

private:
    void declareGlobal(Decl& decl);
    void registerBuiltin(const std::string& name, const TypePtr& returnType, const std::vector<TypePtr>& params);
    void analyzeGlobalVar(VarDecl& decl);
    void analyzeFunction(FunctionDecl& decl);
    void analyzeStmt(Stmt& stmt);
    void analyzeBlock(BlockStmt& block, bool newScope = true);
    void analyzeLocalDecl(VarDecl& decl);
    void analyzeInitializer(Initializer& init, const TypePtr& targetType, bool requireConst);
    void analyzeArrayInitializer(Initializer& init, VarDecl& decl, bool requireConst);
    void enterScope();
    void leaveScope();
    void bindLocal(Decl& decl);
    Decl* lookup(const std::string& name) const;
    Expr& analyzeExpr(Expr& expr);
    TypePtr decayType(const TypePtr& type) const;
    bool isZeroConst(const Expr& expr) const;
    bool isCompatiblePointer(const TypePtr& lhs, const TypePtr& rhs) const;
    bool canAssign(const TypePtr& dst, const TypePtr& src, const Expr* rhsExpr = nullptr) const;
    bool isModifiableLValue(const Expr& expr) const;
    void requireInteger(const Expr& expr, const std::string& context) const;
    void requireScalar(const Expr& expr, const std::string& context) const;
    int64_t foldUnary(UnaryOp op, int64_t value) const;
    int64_t foldBinary(BinaryOp op, int64_t lhs, int64_t rhs) const;

    TypeArena& types_;
    std::unordered_map<std::string, Decl*> globals_;
    std::vector<std::unique_ptr<FunctionDecl>> builtinDecls_;
    std::vector<std::unordered_map<std::string, Decl*>> scopes_;
    FunctionDecl* currentFunction_ = nullptr;
    int loopDepth_ = 0;
};

}  // namespace c2cdm
