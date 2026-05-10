#pragma once

#include "common.hpp"

namespace c2cdm {

struct Type;
struct Expr;
struct Stmt;
struct Decl;
struct VarDecl;
struct FunctionDecl;
struct Initializer;

using TypePtr = std::shared_ptr<Type>;

// Минимальная система типов, общая для парсера, семантики и генератора кода
enum class TypeKind {
    Void,
    Char,
    Int,
    Pointer,
    Array,
    Function,
};

struct Type {
    // Один Type используется и как scalar, и как контейнер для pointer/array/function
    TypeKind kind = TypeKind::Int;
    TypePtr element;
    std::size_t arrayLength = 0;
    bool hasArrayLength = false;
    TypePtr returnType;
    std::vector<TypePtr> params;
    bool isVariadic = false;

    bool isInteger() const {
        return kind == TypeKind::Char || kind == TypeKind::Int;
    }

    bool isScalar() const {
        return isInteger() || kind == TypeKind::Pointer;
    }

    bool isPointer() const {
        return kind == TypeKind::Pointer;
    }

    bool isArray() const {
        return kind == TypeKind::Array;
    }

    bool isFunction() const {
        return kind == TypeKind::Function;
    }

    bool isVoid() const {
        return kind == TypeKind::Void;
    }

    std::size_t size() const {
        // Размеры зафиксированы под CdM-16 ABI: int/pointer = 2, char = 1
        switch (kind) {
        case TypeKind::Void:
            return 0;
        case TypeKind::Char:
            return 1;
        case TypeKind::Int:
        case TypeKind::Pointer:
            return 2;
        case TypeKind::Array:
            return hasArrayLength ? element->size() * arrayLength : 0;
        case TypeKind::Function:
            return 0;
        }
        return 0;
    }

    std::size_t alignment() const {
        switch (kind) {
        case TypeKind::Char:
            return 1;
        case TypeKind::Int:
        case TypeKind::Pointer:
            return 2;
        case TypeKind::Array:
            return element->alignment();
        case TypeKind::Void:
        case TypeKind::Function:
            return 1;
        }
        return 1;
    }

    std::string toString() const {
        // Используется в diagnostics, поэтому формат простой и человекочитаемый
        switch (kind) {
        case TypeKind::Void:
            return "void";
        case TypeKind::Char:
            return "char";
        case TypeKind::Int:
            return "int";
        case TypeKind::Pointer:
            return element->toString() + "*";
        case TypeKind::Array: {
            std::ostringstream out;
            out << element->toString() << "[";
            if (hasArrayLength) {
                out << arrayLength;
            }
            out << "]";
            return out.str();
        }
        case TypeKind::Function: {
            std::ostringstream out;
            out << returnType->toString() << " (";
            for (std::size_t i = 0; i < params.size(); ++i) {
                if (i != 0) {
                    out << ", ";
                }
                out << params[i]->toString();
            }
            out << ")";
            return out.str();
        }
        }
        return "<?>";
    }
};

class TypeArena {
public:
    TypeArena() {
        // Базовые типы можно шарить, производные создаются по мере разбора
        voidType_ = make(TypeKind::Void);
        charType_ = make(TypeKind::Char);
        intType_ = make(TypeKind::Int);
    }

    TypePtr voidType() const { return voidType_; }
    TypePtr charType() const { return charType_; }
    TypePtr intType() const { return intType_; }

    TypePtr pointerTo(const TypePtr& base) {
        // Pointer хранит тип элемента, чтобы pointer arithmetic знал размер шага
        auto ty = make(TypeKind::Pointer);
        ty->element = base;
        return ty;
    }

    TypePtr arrayOf(const TypePtr& base, std::size_t length, bool hasLength = true) {
        // hasLength=false нужен для объявлений вида int a[] до анализа initializer
        auto ty = make(TypeKind::Array);
        ty->element = base;
        ty->arrayLength = length;
        ty->hasArrayLength = hasLength;
        return ty;
    }

    TypePtr functionOf(const TypePtr& ret, const std::vector<TypePtr>& params) {
        auto ty = make(TypeKind::Function);
        ty->returnType = ret;
        ty->params = params;
        return ty;
    }

private:
    TypePtr make(TypeKind kind) {
        auto ty = std::make_shared<Type>();
        ty->kind = kind;
        return ty;
    }

    TypePtr voidType_;
    TypePtr charType_;
    TypePtr intType_;
};

inline bool sameType(const TypePtr& lhs, const TypePtr& rhs) {
    // Сравнение структурное: два int одинаковы даже если это разные Type objects
    if (lhs.get() == rhs.get()) {
        return true;
    }
    if (!lhs || !rhs || lhs->kind != rhs->kind) {
        return false;
    }
    switch (lhs->kind) {
    case TypeKind::Void:
    case TypeKind::Char:
    case TypeKind::Int:
        return true;
    case TypeKind::Pointer:
        return sameType(lhs->element, rhs->element);
    case TypeKind::Array:
        return lhs->hasArrayLength == rhs->hasArrayLength &&
               (!lhs->hasArrayLength || lhs->arrayLength == rhs->arrayLength) &&
               sameType(lhs->element, rhs->element);
    case TypeKind::Function:
        if (!sameType(lhs->returnType, rhs->returnType) || lhs->params.size() != rhs->params.size()) {
            return false;
        }
        for (std::size_t i = 0; i < lhs->params.size(); ++i) {
            if (!sameType(lhs->params[i], rhs->params[i])) {
                return false;
            }
        }
        return true;
    }
    return false;
}

// Узлы AST специально оставлены простыми и похожими на C
enum class ExprKind {
    IntLiteral,
    StringLiteral,
    Name,
    Unary,
    Binary,
    Call,
    Index,
    SizeofType,
    SizeofExpr,
};

enum class StmtKind {
    Block,
    Expr,
    Decl,
    If,
    While,
    For,
    Return,
    Break,
    Continue,
};

enum class DeclKind {
    Var,
    Function,
};

enum class InitializerKind {
    Expr,
    List,
    String,
};

enum class UnaryOp {
    Plus,
    Minus,
    BitNot,
    LogicalNot,
    AddressOf,
    Dereference,
    PreInc,
    PreDec,
    PostInc,
    PostDec,
};

enum class BinaryOp {
    Assign,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Shl,
    Shr,
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    Ne,
    BitAnd,
    BitXor,
    BitOr,
    LogicalAnd,
    LogicalOr,
    AddAssign,
    SubAssign,
    MulAssign,
    DivAssign,
    ModAssign,
    ShlAssign,
    ShrAssign,
    AndAssign,
    XorAssign,
    OrAssign,
};

struct Node {
    explicit Node(SourceLocation location) : location(std::move(location)) {}
    virtual ~Node() = default;

    SourceLocation location;
};

struct Expr : Node {
    Expr(SourceLocation location, ExprKind kind) : Node(std::move(location)), kind(kind) {}

    ExprKind kind;
    TypePtr type;
    // Эти поля заполняет sema; parser их почти не знает
    bool isLValue = false;
    bool isConstexpr = false;
    int64_t constValue = 0;
};

struct IntLiteralExpr : Expr {
    IntLiteralExpr(SourceLocation location, int64_t value)
        : Expr(std::move(location), ExprKind::IntLiteral), value(value) {}

    int64_t value;
};

struct StringLiteralExpr : Expr {
    StringLiteralExpr(SourceLocation location, std::string value)
        : Expr(std::move(location), ExprKind::StringLiteral), value(std::move(value)) {}

    std::string value;
    std::string label;
};

struct NameExpr : Expr {
    NameExpr(SourceLocation location, std::string name)
        : Expr(std::move(location), ExprKind::Name), name(std::move(name)) {}

    std::string name;
    Decl* target = nullptr;
};

struct UnaryExpr : Expr {
    UnaryExpr(SourceLocation location, UnaryOp op, std::unique_ptr<Expr> operand)
        : Expr(std::move(location), ExprKind::Unary), op(op), operand(std::move(operand)) {}

    UnaryOp op;
    std::unique_ptr<Expr> operand;
};

struct BinaryExpr : Expr {
    BinaryExpr(SourceLocation location, BinaryOp op, std::unique_ptr<Expr> left, std::unique_ptr<Expr> right)
        : Expr(std::move(location), ExprKind::Binary), op(op), left(std::move(left)), right(std::move(right)) {}

    BinaryOp op;
    std::unique_ptr<Expr> left;
    std::unique_ptr<Expr> right;
};

struct CallExpr : Expr {
    CallExpr(SourceLocation location, std::unique_ptr<Expr> callee)
        : Expr(std::move(location), ExprKind::Call), callee(std::move(callee)) {}

    std::unique_ptr<Expr> callee;
    std::vector<std::unique_ptr<Expr>> args;
    // Для прямого вызова сюда кладется FunctionDecl, чтобы codegen не работал с именами
    FunctionDecl* directTarget = nullptr;
};

struct IndexExpr : Expr {
    IndexExpr(SourceLocation location, std::unique_ptr<Expr> base, std::unique_ptr<Expr> index)
        : Expr(std::move(location), ExprKind::Index), base(std::move(base)), index(std::move(index)) {}

    std::unique_ptr<Expr> base;
    std::unique_ptr<Expr> index;
};

struct SizeofTypeExpr : Expr {
    SizeofTypeExpr(SourceLocation location, TypePtr targetType)
        : Expr(std::move(location), ExprKind::SizeofType), targetType(std::move(targetType)) {}

    TypePtr targetType;
};

struct SizeofExprExpr : Expr {
    SizeofExprExpr(SourceLocation location, std::unique_ptr<Expr> operand)
        : Expr(std::move(location), ExprKind::SizeofExpr), operand(std::move(operand)) {}

    std::unique_ptr<Expr> operand;
};

struct Initializer : Node {
    Initializer(SourceLocation location, InitializerKind kind) : Node(std::move(location)), kind(kind) {}
    InitializerKind kind;
};

struct ExprInitializer : Initializer {
    ExprInitializer(SourceLocation location, std::unique_ptr<Expr> expr)
        : Initializer(std::move(location), InitializerKind::Expr), expr(std::move(expr)) {}

    std::unique_ptr<Expr> expr;
};

struct ListInitializer : Initializer {
    explicit ListInitializer(SourceLocation location)
        : Initializer(std::move(location), InitializerKind::List) {}

    std::vector<std::unique_ptr<Initializer>> items;
};

struct StringInitializer : Initializer {
    StringInitializer(SourceLocation location, std::string value)
        : Initializer(std::move(location), InitializerKind::String), value(std::move(value)) {}

    std::string value;
};

struct Stmt : Node {
    Stmt(SourceLocation location, StmtKind kind) : Node(std::move(location)), kind(kind) {}
    StmtKind kind;
};

struct BlockStmt : Stmt {
    explicit BlockStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::Block) {}

    std::vector<std::unique_ptr<Stmt>> items;
};

struct ExprStmt : Stmt {
    ExprStmt(SourceLocation location, std::unique_ptr<Expr> expr)
        : Stmt(std::move(location), StmtKind::Expr), expr(std::move(expr)) {}

    std::unique_ptr<Expr> expr;
};

struct DeclStmt : Stmt {
    explicit DeclStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::Decl) {}

    std::vector<std::unique_ptr<VarDecl>> decls;
};

struct IfStmt : Stmt {
    explicit IfStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::If) {}

    std::unique_ptr<Expr> condition;
    std::unique_ptr<Stmt> thenStmt;
    std::unique_ptr<Stmt> elseStmt;
};

struct WhileStmt : Stmt {
    explicit WhileStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::While) {}

    std::unique_ptr<Expr> condition;
    std::unique_ptr<Stmt> body;
};

struct ForStmt : Stmt {
    explicit ForStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::For) {}

    std::unique_ptr<Stmt> init;
    std::unique_ptr<Expr> condition;
    std::unique_ptr<Expr> step;
    std::unique_ptr<Stmt> body;
};

struct ReturnStmt : Stmt {
    ReturnStmt(SourceLocation location, std::unique_ptr<Expr> value)
        : Stmt(std::move(location), StmtKind::Return), value(std::move(value)) {}

    std::unique_ptr<Expr> value;
};

struct BreakStmt : Stmt {
    explicit BreakStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::Break) {}
};

struct ContinueStmt : Stmt {
    explicit ContinueStmt(SourceLocation location) : Stmt(std::move(location), StmtKind::Continue) {}
};

struct Decl : Node {
    Decl(SourceLocation location, DeclKind kind, std::string name)
        : Node(std::move(location)), kind(kind), name(std::move(name)) {}

    DeclKind kind;
    std::string name;
    TypePtr type;
    std::string asmName;
};

struct VarDecl : Decl {
    VarDecl(SourceLocation location, std::string name)
        : Decl(std::move(location), DeclKind::Var, std::move(name)) {}

    std::unique_ptr<Initializer> initializer;
    bool isGlobal = false;
    bool isParameter = false;
    bool isLocalStaticString = false;
    // frameOffset заполняется codegen при раскладке кадра функции
    int frameOffset = 0;
    std::size_t stackSize = 0;
    std::size_t alignment = 1;
};

struct FunctionDecl : Decl {
    FunctionDecl(SourceLocation location, std::string name)
        : Decl(std::move(location), DeclKind::Function, std::move(name)) {}

    std::vector<std::unique_ptr<VarDecl>> params;
    std::unique_ptr<BlockStmt> body;
    bool isPrototype = false;
    bool helper = false;
    bool isBuiltin = false;
    int frameSize = 0;
};

struct TranslationUnit {
    // Один входной файл компилируется как одна translation unit
    std::vector<std::unique_ptr<Decl>> decls;
};

inline bool isAssignment(BinaryOp op) {
    switch (op) {
    case BinaryOp::Assign:
    case BinaryOp::AddAssign:
    case BinaryOp::SubAssign:
    case BinaryOp::MulAssign:
    case BinaryOp::DivAssign:
    case BinaryOp::ModAssign:
    case BinaryOp::ShlAssign:
    case BinaryOp::ShrAssign:
    case BinaryOp::AndAssign:
    case BinaryOp::XorAssign:
    case BinaryOp::OrAssign:
        return true;
    default:
        return false;
    }
}

inline bool isCompoundAssignment(BinaryOp op) {
    return isAssignment(op) && op != BinaryOp::Assign;
}

}  // namespace c2cdm
