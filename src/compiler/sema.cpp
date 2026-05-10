#include "sema.hpp"

namespace c2cdm {

namespace {

std::size_t initializerItemCount(const Initializer& init) {
    // Нужно для массивов без явного размера: int a[] = {1, 2, 3}
    if (init.kind == InitializerKind::String) {
        return static_cast<const StringInitializer&>(init).value.size() + 1;
    }
    if (init.kind == InitializerKind::List) {
        return static_cast<const ListInitializer&>(init).items.size();
    }
    return 1;
}

}  // namespace

Sema::Sema(TypeArena& types) : types_(types) {
    TypePtr intType = types_.intType();
    TypePtr charPtr = types_.pointerTo(types_.charType());

    // Встроенные функции регистрируются до пользовательских объявлений
    registerBuiltin("cdm_putchar", intType, {intType});
    registerBuiltin("cdm_getchar", intType, {});
    registerBuiltin("puts", intType, {charPtr});
    registerBuiltin("gets", charPtr, {charPtr});
    registerBuiltin("printf", intType, {charPtr});
    registerBuiltin("scanf", intType, {charPtr});
}

void Sema::registerBuiltin(const std::string& name, const TypePtr& returnType, const std::vector<TypePtr>& params) {
    // Builtin выглядит для остального компилятора как обычный прототип функции
    auto decl = std::make_unique<FunctionDecl>(SourceLocation{"<builtin>", 1, 1}, name);
    decl->type = types_.functionOf(returnType, params);
    decl->isPrototype = true;
    decl->isBuiltin = true;
    decl->asmName = "__c2cdm_builtin_" + name;
    globals_[name] = decl.get();
    builtinDecls_.push_back(std::move(decl));
}

void Sema::enterScope() {
    scopes_.emplace_back();
}

void Sema::leaveScope() {
    scopes_.pop_back();
}

void Sema::bindLocal(Decl& decl) {
    auto& scope = scopes_.back();
    if (scope.count(decl.name)) {
        fail(decl.location, "Duplicate declaration of '" + decl.name + "'");
    }
    scope[decl.name] = &decl;
}

Decl* Sema::lookup(const std::string& name) const {
    // Поиск идет из внутренней области наружу, потом в глобальные имена
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found != it->end()) {
            return found->second;
        }
    }
    auto global = globals_.find(name);
    if (global != globals_.end()) {
        return global->second;
    }
    return nullptr;
}

void Sema::declareGlobal(Decl& decl) {
    // Первый проход по top-level именам ловит конфликты до проверки тел функций
    if (decl.name == "__start" || decl.name == "default_handler" || decl.name.rfind("__c2cdm_", 0) == 0) {
        fail(decl.location, "Name is reserved for compiler internals: " + decl.name);
    }
    auto it = globals_.find(decl.name);
    if (it == globals_.end()) {
        globals_[decl.name] = &decl;
        decl.asmName = decl.name;
        return;
    }
    Decl* prior = it->second;
    if (decl.kind != prior->kind) {
        fail(decl.location, "Conflicting declaration of '" + decl.name + "'");
    }
    if (decl.kind == DeclKind::Function) {
        auto& current = static_cast<FunctionDecl&>(decl);
        auto& previous = static_cast<FunctionDecl&>(*prior);
        if (!sameType(current.type, previous.type)) {
            fail(decl.location, "Conflicting function type for '" + decl.name + "'");
        }
        if (previous.isBuiltin && !current.isPrototype) {
            fail(decl.location, "Cannot define builtin function '" + decl.name + "'");
        }
        if (!current.isPrototype && !previous.isPrototype) {
            fail(decl.location, "Duplicate function definition for '" + decl.name + "'");
        }
        decl.asmName = previous.asmName.empty() ? decl.name : previous.asmName;
        return;
    }
    fail(decl.location, "Duplicate global declaration of '" + decl.name + "'");
}

TypePtr Sema::decayType(const TypePtr& type) const {
    // Массив в выражении обычно превращается в указатель на первый элемент
    if (type->kind == TypeKind::Array) {
        return types_.pointerTo(type->element);
    }
    return type;
}

bool Sema::isZeroConst(const Expr& expr) const {
    return expr.isConstexpr && expr.constValue == 0;
}

bool Sema::isCompatiblePointer(const TypePtr& lhs, const TypePtr& rhs) const {
    if (!lhs->isPointer() || !rhs->isPointer()) {
        return false;
    }
    return sameType(lhs->element, rhs->element) || lhs->element->isVoid() || rhs->element->isVoid();
}

bool Sema::canAssign(const TypePtr& dst, const TypePtr& src, const Expr* rhsExpr) const {
    (void)rhsExpr;
    if (dst->isInteger() && src->isInteger()) {
        return true;
    }
    if (dst->isPointer()) {
        if (src->isPointer() && isCompatiblePointer(dst, src)) {
            return true;
        }
        // Целое -> указатель разрешено как удобство для MMIO-адресов
        if (src->isInteger()) {
            return true;
        }
    }
    return sameType(dst, src);
}

bool Sema::isModifiableLValue(const Expr& expr) const {
    // Массивы являются lvalue, но присваивать им нельзя
    if (!expr.isLValue || !expr.type) {
        return false;
    }
    return !expr.type->isArray() && !expr.type->isFunction();
}

void Sema::requireInteger(const Expr& expr, const std::string& context) const {
    if (!decayType(expr.type)->isInteger()) {
        fail(expr.location, context + " requires integer operand");
    }
}

void Sema::requireScalar(const Expr& expr, const std::string& context) const {
    TypePtr ty = decayType(expr.type);
    if (!ty->isScalar()) {
        fail(expr.location, context + " requires scalar operand");
    }
}

int64_t Sema::foldUnary(UnaryOp op, int64_t value) const {
    switch (op) {
    case UnaryOp::Plus: return static_cast<int16_t>(value);
    case UnaryOp::Minus: return static_cast<int16_t>(-value);
    case UnaryOp::BitNot: return static_cast<int16_t>(~value);
    case UnaryOp::LogicalNot: return value ? 0 : 1;
    default: break;
    }
    return value;
}

int64_t Sema::foldBinary(BinaryOp op, int64_t lhs, int64_t rhs) const {
    switch (op) {
    case BinaryOp::Add: return static_cast<int16_t>(lhs + rhs);
    case BinaryOp::Sub: return static_cast<int16_t>(lhs - rhs);
    case BinaryOp::Mul: return static_cast<int16_t>(lhs * rhs);
    case BinaryOp::Div:
        if (rhs == 0) return 0;
        return static_cast<int16_t>(lhs / rhs);
    case BinaryOp::Mod:
        if (rhs == 0) return 0;
        return static_cast<int16_t>(lhs % rhs);
    case BinaryOp::Shl: return static_cast<int16_t>(lhs << rhs);
    case BinaryOp::Shr: return static_cast<int16_t>(static_cast<int16_t>(lhs) >> rhs);
    case BinaryOp::BitAnd: return static_cast<int16_t>(lhs & rhs);
    case BinaryOp::BitXor: return static_cast<int16_t>(lhs ^ rhs);
    case BinaryOp::BitOr: return static_cast<int16_t>(lhs | rhs);
    case BinaryOp::Lt: return lhs < rhs;
    case BinaryOp::Le: return lhs <= rhs;
    case BinaryOp::Gt: return lhs > rhs;
    case BinaryOp::Ge: return lhs >= rhs;
    case BinaryOp::Eq: return lhs == rhs;
    case BinaryOp::Ne: return lhs != rhs;
    case BinaryOp::LogicalAnd: return (lhs != 0) && (rhs != 0);
    case BinaryOp::LogicalOr: return (lhs != 0) || (rhs != 0);
    default:
        break;
    }
    return 0;
}

void Sema::analyze(TranslationUnit& unit) {
    // Сначала регистрируем все глобальные имена, чтобы функции могли вызывать друг друга
    for (auto& decl : unit.decls) {
        declareGlobal(*decl);
    }
    for (auto& decl : unit.decls) {
        if (decl->kind == DeclKind::Var) {
            analyzeGlobalVar(static_cast<VarDecl&>(*decl));
        } else {
            analyzeFunction(static_cast<FunctionDecl&>(*decl));
        }
    }
}

void Sema::analyzeGlobalVar(VarDecl& decl) {
    // Глобальные инициализаторы обязаны быть constexpr, чтобы их можно было положить в asm data
    if (decl.type->isVoid() || decl.type->isFunction()) {
        fail(decl.location, "Invalid global variable type for '" + decl.name + "'");
    }
    if (decl.type->isArray() && !decl.type->hasArrayLength) {
        if (!decl.initializer) {
            fail(decl.location, "Array '" + decl.name + "' requires an initializer to deduce size");
        }
        std::size_t count = initializerItemCount(*decl.initializer);
        decl.type = types_.arrayOf(decl.type->element, count, true);
    }
    if (decl.initializer) {
        if (decl.type->isArray()) {
            analyzeArrayInitializer(*decl.initializer, decl, true);
        } else {
            analyzeInitializer(*decl.initializer, decl.type, true);
        }
    }
}

void Sema::analyzeArrayInitializer(Initializer& init, VarDecl& decl, bool requireConst) {
    // Строковый литерал разрешен только для char arrays
    TypePtr elemType = decl.type->element;
    if (init.kind == InitializerKind::String) {
        if (elemType->kind != TypeKind::Char) {
            fail(init.location, "String initializer only allowed for char arrays");
        }
        std::size_t count = static_cast<const StringInitializer&>(init).value.size() + 1;
        if (!decl.type->hasArrayLength) {
            decl.type = types_.arrayOf(elemType, count, true);
        } else if (count > decl.type->arrayLength) {
            fail(init.location, "String initializer is larger than array '" + decl.name + "'");
        }
        return;
    }
    if (init.kind == InitializerKind::Expr) {
        if (!decl.type->hasArrayLength || decl.type->arrayLength != 1) {
            fail(init.location, "Scalar initializer cannot initialize entire array '" + decl.name + "'");
        }
        analyzeInitializer(init, elemType, requireConst);
        return;
    }
    auto& list = static_cast<ListInitializer&>(init);
    if (!decl.type->hasArrayLength) {
        decl.type = types_.arrayOf(elemType, list.items.size(), true);
    } else if (list.items.size() > decl.type->arrayLength) {
        fail(init.location, "Too many elements in initializer for array '" + decl.name + "'");
    }
    for (auto& item : list.items) {
        analyzeInitializer(*item, elemType, requireConst);
    }
}

void Sema::analyzeInitializer(Initializer& init, const TypePtr& targetType, bool requireConst) {
    if (targetType->isArray()) {
        VarDecl fake(init.location, "<array-init>");
        fake.type = targetType;
        analyzeArrayInitializer(init, fake, requireConst);
        return;
    }
    if (init.kind != InitializerKind::Expr) {
        fail(init.location, "Aggregate initializer not valid for scalar type " + targetType->toString());
    }
    auto& expr = analyzeExpr(*static_cast<ExprInitializer&>(init).expr);
    TypePtr rhsType = decayType(expr.type);
    if (!canAssign(targetType, rhsType, &expr)) {
        fail(expr.location, "Cannot initialize " + targetType->toString() + " with " + rhsType->toString());
    }
    if (requireConst && !expr.isConstexpr) {
        fail(expr.location, "Global initializer must be a constant expression");
    }
}

void Sema::analyzeFunction(FunctionDecl& decl) {
    // Прототипы не имеют тела, но участвуют в проверке вызовов
    if (decl.type->returnType->isArray() || decl.type->returnType->isFunction()) {
        fail(decl.location, "Unsupported function return type for '" + decl.name + "'");
    }
    if (decl.isPrototype) {
        return;
    }
    currentFunction_ = &decl;
    enterScope();
    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        auto& param = *decl.params[i];
        if (param.name.empty()) {
            param.name = "__anon_param_" + std::to_string(i);
        }
        if (param.type->isVoid()) {
            fail(param.location, "Parameter '" + param.name + "' cannot have void type");
        }
        bindLocal(param);
    }
    analyzeBlock(*decl.body, false);
    leaveScope();
    currentFunction_ = nullptr;
}

void Sema::analyzeBlock(BlockStmt& block, bool newScope) {
    if (newScope) {
        enterScope();
    }
    for (auto& item : block.items) {
        analyzeStmt(*item);
    }
    if (newScope) {
        leaveScope();
    }
}

void Sema::analyzeLocalDecl(VarDecl& decl) {
    if (decl.type->isVoid() || decl.type->isFunction()) {
        fail(decl.location, "Invalid local variable type for '" + decl.name + "'");
    }
    if (decl.type->isArray() && !decl.type->hasArrayLength) {
        if (!decl.initializer) {
            fail(decl.location, "Array '" + decl.name + "' requires an initializer to deduce size");
        }
        decl.type = types_.arrayOf(decl.type->element, initializerItemCount(*decl.initializer), true);
    }
    bindLocal(decl);
    if (decl.initializer) {
        if (decl.type->isArray()) {
            analyzeArrayInitializer(*decl.initializer, decl, false);
        } else {
            analyzeInitializer(*decl.initializer, decl.type, false);
        }
    }
}

void Sema::analyzeStmt(Stmt& stmt) {
    // Проверка statement также поддерживает текущую глубину циклов для break/continue
    switch (stmt.kind) {
    case StmtKind::Block:
        analyzeBlock(static_cast<BlockStmt&>(stmt), true);
        break;
    case StmtKind::Expr: {
        auto& exprStmt = static_cast<ExprStmt&>(stmt);
        if (exprStmt.expr) {
            analyzeExpr(*exprStmt.expr);
        }
        break;
    }
    case StmtKind::Decl: {
        auto& declStmt = static_cast<DeclStmt&>(stmt);
        for (auto& decl : declStmt.decls) {
            analyzeLocalDecl(*decl);
        }
        break;
    }
    case StmtKind::If: {
        auto& ifStmt = static_cast<IfStmt&>(stmt);
        requireScalar(analyzeExpr(*ifStmt.condition), "if");
        analyzeStmt(*ifStmt.thenStmt);
        if (ifStmt.elseStmt) {
            analyzeStmt(*ifStmt.elseStmt);
        }
        break;
    }
    case StmtKind::While: {
        auto& whileStmt = static_cast<WhileStmt&>(stmt);
        requireScalar(analyzeExpr(*whileStmt.condition), "while");
        ++loopDepth_;
        analyzeStmt(*whileStmt.body);
        --loopDepth_;
        break;
    }
    case StmtKind::For: {
        auto& forStmt = static_cast<ForStmt&>(stmt);
        enterScope();
        if (forStmt.init) {
            analyzeStmt(*forStmt.init);
        }
        if (forStmt.condition) {
            requireScalar(analyzeExpr(*forStmt.condition), "for");
        }
        if (forStmt.step) {
            analyzeExpr(*forStmt.step);
        }
        ++loopDepth_;
        analyzeStmt(*forStmt.body);
        --loopDepth_;
        leaveScope();
        break;
    }
    case StmtKind::Return: {
        auto& ret = static_cast<ReturnStmt&>(stmt);
        TypePtr retType = currentFunction_->type->returnType;
        if (retType->isVoid()) {
            if (ret.value) {
                fail(ret.location, "Void function cannot return a value");
            }
        } else {
            if (!ret.value) {
                fail(ret.location, "Non-void function must return a value");
            }
            Expr& value = analyzeExpr(*ret.value);
            if (!canAssign(retType, decayType(value.type), &value)) {
                fail(value.location, "Return type mismatch: expected " + retType->toString());
            }
        }
        break;
    }
    case StmtKind::Break:
    case StmtKind::Continue:
        if (loopDepth_ <= 0) {
            fail(stmt.location, (stmt.kind == StmtKind::Break ? "break" : "continue") + std::string(" outside loop"));
        }
        break;
    }
}

Expr& Sema::analyzeExpr(Expr& expr) {
    // Этот проход выставляет типы выражений и помечает lvalue
    switch (expr.kind) {
    case ExprKind::IntLiteral: {
        expr.type = types_.intType();
        expr.isConstexpr = true;
        expr.constValue = static_cast<IntLiteralExpr&>(expr).value;
        break;
    }
    case ExprKind::StringLiteral: {
        auto& stringExpr = static_cast<StringLiteralExpr&>(expr);
        // Тип строкового литерала - char[N], дальше он decay'ится в char* при необходимости
        expr.type = types_.arrayOf(types_.charType(), stringExpr.value.size() + 1, true);
        break;
    }
    case ExprKind::Name: {
        auto& name = static_cast<NameExpr&>(expr);
        // Здесь имя связывается с конкретным Decl, чтобы codegen больше не искал символы
        Decl* target = lookup(name.name);
        if (!target) {
            fail(expr.location, "Unknown identifier '" + name.name + "'");
        }
        name.target = target;
        expr.type = target->type;
        expr.isLValue = target->kind == DeclKind::Var;
        break;
    }
    case ExprKind::Unary: {
        auto& unary = static_cast<UnaryExpr&>(expr);
        Expr& operand = analyzeExpr(*unary.operand);
        switch (unary.op) {
        case UnaryOp::Plus:
        case UnaryOp::Minus:
        case UnaryOp::BitNot:
            requireInteger(operand, "Unary operator");
            expr.type = types_.intType();
            break;
        case UnaryOp::LogicalNot:
            requireScalar(operand, "Logical not");
            expr.type = types_.intType();
            break;
        case UnaryOp::AddressOf:
            // & требует адресуемое выражение; строковый литерал допускается как специальный случай
            if (!operand.isLValue && operand.kind != ExprKind::StringLiteral) {
                fail(operand.location, "Address-of requires lvalue");
            }
            expr.type = types_.pointerTo(operand.type);
            break;
        case UnaryOp::Dereference: {
            // *ptr снова дает lvalue, если элемент не является функцией
            TypePtr operandType = decayType(operand.type);
            if (!operandType->isPointer()) {
                fail(operand.location, "Dereference requires pointer operand");
            }
            expr.type = operandType->element;
            expr.isLValue = !expr.type->isFunction();
            break;
        }
        case UnaryOp::PreInc:
        case UnaryOp::PreDec:
        case UnaryOp::PostInc:
        case UnaryOp::PostDec:
            if (!isModifiableLValue(operand)) {
                fail(operand.location, "Increment/decrement requires modifiable lvalue");
            }
            if (!(operand.type->isInteger() || operand.type->isPointer())) {
                fail(operand.location, "Increment/decrement requires integer or pointer");
            }
            expr.type = operand.type;
            break;
        }
        if (operand.isConstexpr &&
            (unary.op == UnaryOp::Plus || unary.op == UnaryOp::Minus || unary.op == UnaryOp::BitNot ||
             unary.op == UnaryOp::LogicalNot)) {
            expr.isConstexpr = true;
            expr.constValue = foldUnary(unary.op, operand.constValue);
        }
        break;
    }
    case ExprKind::Binary: {
        auto& binary = static_cast<BinaryExpr&>(expr);
        Expr& left = analyzeExpr(*binary.left);
        Expr& right = analyzeExpr(*binary.right);
        TypePtr leftType = decayType(left.type);
        TypePtr rightType = decayType(right.type);
        switch (binary.op) {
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
            if (!isModifiableLValue(left)) {
                fail(left.location, "Assignment requires modifiable lvalue");
            }
            // Для compound assignment проверяем именно операцию, а не только итоговое присваивание
            if (binary.op == BinaryOp::Assign) {
                if (!canAssign(left.type, rightType, &right)) {
                    fail(right.location, "Incompatible assignment to " + left.type->toString());
                }
            } else {
                if (binary.op == BinaryOp::AddAssign || binary.op == BinaryOp::SubAssign) {
                    if (left.type->isPointer()) {
                        if (!rightType->isInteger()) {
                            fail(right.location, "Pointer compound assignment requires integer RHS");
                        }
                    } else if (!(leftType->isInteger() && rightType->isInteger())) {
                        fail(binary.location, "Compound arithmetic assignment requires integer operands");
                    }
                } else {
                    requireInteger(left, "Compound assignment");
                    requireInteger(right, "Compound assignment");
                }
            }
            expr.type = left.type;
            break;
        case BinaryOp::Add:
        case BinaryOp::Sub:
            // Add/sub поддерживают и обычные int, и pointer arithmetic
            if (leftType->isInteger() && rightType->isInteger()) {
                expr.type = types_.intType();
            } else if (binary.op == BinaryOp::Add && leftType->isPointer() && rightType->isInteger()) {
                expr.type = leftType;
            } else if (binary.op == BinaryOp::Add && leftType->isInteger() && rightType->isPointer()) {
                expr.type = rightType;
            } else if (binary.op == BinaryOp::Sub && leftType->isPointer() && rightType->isInteger()) {
                expr.type = leftType;
            } else if (binary.op == BinaryOp::Sub && leftType->isPointer() && rightType->isPointer() &&
                       sameType(leftType->element, rightType->element)) {
                expr.type = types_.intType();
            } else {
                fail(binary.location, "Invalid operands for additive expression");
            }
            break;
        case BinaryOp::Mul:
        case BinaryOp::Div:
        case BinaryOp::Mod:
        case BinaryOp::Shl:
        case BinaryOp::Shr:
        case BinaryOp::BitAnd:
        case BinaryOp::BitXor:
        case BinaryOp::BitOr:
            requireInteger(left, "Binary operator");
            requireInteger(right, "Binary operator");
            expr.type = types_.intType();
            break;
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge:
            if ((leftType->isInteger() && rightType->isInteger()) ||
                (leftType->isPointer() && rightType->isPointer() && sameType(leftType->element, rightType->element))) {
                expr.type = types_.intType();
            } else {
                fail(binary.location, "Invalid operands for relational expression");
            }
            break;
        case BinaryOp::Eq:
        case BinaryOp::Ne:
            if ((leftType->isInteger() && rightType->isInteger()) ||
                (leftType->isPointer() && rightType->isPointer() && isCompatiblePointer(leftType, rightType)) ||
                (leftType->isPointer() && rightType->isInteger() && isZeroConst(right)) ||
                (rightType->isPointer() && leftType->isInteger() && isZeroConst(left))) {
                expr.type = types_.intType();
            } else {
                fail(binary.location, "Invalid operands for equality expression");
            }
            break;
        case BinaryOp::LogicalAnd:
        case BinaryOp::LogicalOr:
            requireScalar(left, "Logical operator");
            requireScalar(right, "Logical operator");
            expr.type = types_.intType();
            break;
        }
        if (!isAssignment(binary.op) && left.isConstexpr && right.isConstexpr &&
            leftType->isInteger() && rightType->isInteger()) {
            expr.isConstexpr = true;
            expr.constValue = foldBinary(binary.op, left.constValue, right.constValue);
        }
        break;
    }
        case ExprKind::Call: {
        auto& call = static_cast<CallExpr&>(expr);
        Expr& callee = analyzeExpr(*call.callee);
        TypePtr calleeType = callee.type;
        if (callee.kind == ExprKind::Name) {
            // Прямой вызов запоминает FunctionDecl, чтобы codegen мог вызвать метку напрямую
            auto* name = static_cast<NameExpr*>(call.callee.get());
            if (name->target && name->target->kind == DeclKind::Function) {
                call.directTarget = static_cast<FunctionDecl*>(name->target);
                calleeType = call.directTarget->type;
            }
        }
        if (!calleeType->isFunction()) {
            fail(call.location, "Call requires function designator");
        }
        if (call.directTarget && call.directTarget->isBuiltin &&
            (call.directTarget->name == "printf" || call.directTarget->name == "scanf")) {
            // printf/scanf имеют ограниченный pseudo-varargs: максимум одна подстановка
            const std::string& builtinName = call.directTarget->name;
            if (builtinName == "printf") {
                if (call.args.size() != 1 && call.args.size() != 2) {
                    fail(call.location, "printf expects a format string and optionally one argument");
                }
            } else {
                if (call.args.size() != 1 && call.args.size() != 2) {
                    fail(call.location, "scanf expects a destination or a format string and one destination");
                }
            }

            for (std::size_t i = 0; i < call.args.size(); ++i) {
                Expr& arg = analyzeExpr(*call.args[i]);
                TypePtr argType = decayType(arg.type);
                if (i == 0) {
                    if (!canAssign(types_.pointerTo(types_.charType()), argType, &arg)) {
                        fail(arg.location, builtinName + " first argument must be char*");
                    }
                } else if (builtinName == "printf") {
                    if (!argType->isScalar()) {
                        fail(arg.location, "printf substitution argument must be scalar");
                    }
                } else if (!argType->isPointer()) {
                    fail(arg.location, "scanf destination argument must be a pointer");
                }
            }
            expr.type = calleeType->returnType;
            break;
        }
        if (call.args.size() != calleeType->params.size()) {
            fail(call.location, "Function expects " + std::to_string(calleeType->params.size()) +
                                    " arguments but got " + std::to_string(call.args.size()));
        }
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            Expr& arg = analyzeExpr(*call.args[i]);
            TypePtr argType = decayType(arg.type);
            if (!canAssign(calleeType->params[i], argType, &arg)) {
                fail(arg.location, "Argument type mismatch at position " + std::to_string(i + 1));
            }
        }
        expr.type = calleeType->returnType;
        break;
    }
    case ExprKind::Index: {
        auto& indexExpr = static_cast<IndexExpr&>(expr);
        Expr& base = analyzeExpr(*indexExpr.base);
        Expr& index = analyzeExpr(*indexExpr.index);
        TypePtr baseType = decayType(base.type);
        if (!baseType->isPointer()) {
            fail(base.location, "Indexing requires pointer or array operand");
        }
        requireInteger(index, "Array indexing");
        expr.type = baseType->element;
        expr.isLValue = !expr.type->isFunction();
        break;
    }
    case ExprKind::SizeofType: {
        auto& sz = static_cast<SizeofTypeExpr&>(expr);
        if (sz.targetType->isVoid() || sz.targetType->isFunction()) {
            fail(sz.location, "sizeof does not accept this type");
        }
        expr.type = types_.intType();
        expr.isConstexpr = true;
        expr.constValue = static_cast<int64_t>(sz.targetType->size());
        break;
    }
    case ExprKind::SizeofExpr: {
        auto& sz = static_cast<SizeofExprExpr&>(expr);
        Expr& operand = analyzeExpr(*sz.operand);
        if (operand.type->isVoid() || operand.type->isFunction()) {
            fail(operand.location, "sizeof does not accept this expression type");
        }
        expr.type = types_.intType();
        expr.isConstexpr = true;
        expr.constValue = static_cast<int64_t>(operand.type->size());
        break;
    }
    }
    return expr;
}

}  // namespace c2cdm
