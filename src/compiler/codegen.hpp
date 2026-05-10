#pragma once

#include "ast.hpp"

namespace c2cdm {

class CodeGenerator {
public:
    // MMIO-адреса, которые используют встроенные функции ввода-вывода
    struct IoConfig {
        int scanfData = 0xef00;
        int scanfStrobe = 0xef02;
        int printfStrobe = 0xef04;
        int printfData = 0xef06;
    };

    explicit CodeGenerator(TypeArena& types);

    void setIoConfig(IoConfig config);
    std::string generate(TranslationUnit& unit);

private:
    // Значение выражения может жить в регистре или оставаться небольшой константой
    struct Value {
        TypePtr type;
        int reg = -1;
        bool isConst = false;
        int64_t constValue = 0;
    };

    enum class AddressKind {
        Frame,
        Global,
        Register,
    };

    struct Address {
        AddressKind kind = AddressKind::Global;
        TypePtr type;
        int frameOffset = 0;
        std::string label;
        int reg = -1;
    };

    struct FunctionContext {
        // Состояние текущей функции во время прямой эмиссии asm
        FunctionDecl* function = nullptr;
        std::string exitLabel;
        std::vector<std::pair<std::string, std::string>> loopLabels;
        std::array<bool, 7> regUsed{};
        int labelCounter = 0;
    };

    void emitPreamble();
    void emitGlobals(TranslationUnit& unit);
    void emitFunction(FunctionDecl& function);
    void emitStmt(FunctionContext& ctx, Stmt& stmt);
    void emitLocalDeclInit(FunctionContext& ctx, VarDecl& decl);
    void emitInitializerToVar(FunctionContext& ctx, VarDecl& decl, Initializer& init, int baseOffset = 0);
    void emitGlobalVar(VarDecl& decl);
    void emitStringLiterals();
    void emitHelpers();

    void layoutFunction(FunctionDecl& function);
    void collectLocals(Stmt& stmt, std::vector<VarDecl*>& locals);

    Value emitValue(FunctionContext& ctx, Expr& expr);
    Value emitBinaryValue(FunctionContext& ctx, BinaryExpr& expr);
    Value emitComparisonValue(FunctionContext& ctx, BinaryExpr& expr);
    Value emitLogicalValue(FunctionContext& ctx, BinaryExpr& expr);
    Value emitCall(FunctionContext& ctx, CallExpr& expr);
    Value emitAssignment(FunctionContext& ctx, BinaryExpr& expr);
    Value emitIncDec(FunctionContext& ctx, UnaryExpr& expr, bool isInc, bool isPost);
    Address emitAddress(FunctionContext& ctx, Expr& expr);
    Value loadFromAddress(FunctionContext& ctx, const Address& address, const TypePtr& valueType);
    void storeToAddress(FunctionContext& ctx, const Address& address, const TypePtr& valueType, Value value);
    Value materialize(FunctionContext& ctx, Value value);
    void release(FunctionContext& ctx, Value value);
    int acquireReg(FunctionContext& ctx);
    void releaseReg(FunctionContext& ctx, int reg);
    std::vector<int> usedRegs(const FunctionContext& ctx) const;

    void emitCondition(FunctionContext& ctx, Expr& expr, const std::string& trueLabel, const std::string& falseLabel);
    void emitComparisonBranch(FunctionContext& ctx, BinaryExpr& expr, const std::string& trueLabel, const std::string& falseLabel);

    std::pair<Value, Value> emitOrderedPair(FunctionContext& ctx, Expr& first, Expr& second);
    bool exprHasCall(const Expr& expr) const;
    int exprWeight(const Expr& expr) const;
    bool isSmallImm(int64_t value) const;
    bool isWordFrameOffset(int offset) const;
    bool isByteFrameOffset(int offset) const;
    int typeStepSize(const TypePtr& type) const;
    std::string newLabel(FunctionContext& ctx, const std::string& prefix);
    std::string registerName(int reg) const;
    std::string ensureStringLabel(StringLiteralExpr& expr);
    void emitLine(const std::string& line);
    void emitLabel(const std::string& label);
    void emitLoadAddress(FunctionContext& ctx, const Address& address, int destReg);
    void emitMoveIfNeeded(int srcReg, int destReg);
    void emitShiftConst(FunctionContext& ctx, const std::string& mnemonic, int reg, int amount);
    Value emitShiftValue(FunctionContext& ctx, BinaryExpr& expr, const std::string& helperName, const std::string& mnemonic);
    Value callHelper(FunctionContext& ctx, const std::string& helperName, Value lhs, Value rhs, const TypePtr& resultType);
    void emitPushValue(FunctionContext& ctx, Value value);
    void emitFunctionCallRaw(FunctionContext& ctx, const std::string& name, int argBytes);
    void emitBranch(const std::string& mnemonic, const std::string& label);
    void emitMulHelper();
    void emitDivHelper();
    void emitModHelper();
    void emitShiftHelper(const std::string& name, const std::string& mnemonic);
    void emitBuiltinHelper(const std::string& name);
    bool usesIoCoreHelpers() const;
    void emitIoCoreHelpers();

    TypeArena& types_;
    IoConfig ioConfig_;
    std::vector<std::string> lines_;
    std::vector<std::pair<std::string, std::string>> stringLiterals_;
    int stringCounter_ = 0;
    bool needMulHelper_ = false;
    bool needDivHelper_ = false;
    bool needModHelper_ = false;
    bool needShlHelper_ = false;
    bool needShrHelper_ = false;
    bool needShraHelper_ = false;
    std::set<std::string> usedBuiltinNames_;
};

}  // namespace c2cdm
