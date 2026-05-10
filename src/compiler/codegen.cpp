#include "codegen.hpp"

namespace c2cdm {

namespace {

int alignTo(int value, int alignment) {
    if (alignment <= 1) {
        return value;
    }
    int rem = value % alignment;
    return rem == 0 ? value : value + (alignment - rem);
}

bool isCharLike(const TypePtr& type) {
    return type->kind == TypeKind::Char;
}

}  // namespace

CodeGenerator::CodeGenerator(TypeArena& types) : types_(types) {}

void CodeGenerator::setIoConfig(IoConfig config) {
    ioConfig_ = config;
}

std::string CodeGenerator::generate(TranslationUnit& unit) {
    // Генератор хранит результат как список строк, чтобы легко добавлять метки и helpers
    lines_.clear();
    stringLiterals_.clear();
    stringCounter_ = 0;
    needMulHelper_ = false;
    needDivHelper_ = false;
    needModHelper_ = false;
    needShlHelper_ = false;
    needShrHelper_ = false;
    needShraHelper_ = false;
    usedBuiltinNames_.clear();

    emitPreamble();

    // Сначала эмитим пользовательские функции, а globals/string literals кладем в конец секции
    bool foundMain = false;
    for (auto& decl : unit.decls) {
        if (decl->kind == DeclKind::Function) {
            auto& function = static_cast<FunctionDecl&>(*decl);
            if (!function.isPrototype) {
                emitFunction(function);
            }
            if (function.name == "main" && !function.isPrototype) {
                foundMain = true;
            }
        }
    }
    if (!foundMain) {
        throw std::runtime_error("No definition of main() found");
    }

    emitHelpers();
    emitStringLiterals();
    emitGlobals(unit);
    emitLine("end.");

    std::ostringstream out;
    for (const auto& line : lines_) {
        out << line << '\n';
    }
    return out.str();
}

void CodeGenerator::emitPreamble() {
    // Все видимые метки держим в одном rsect, иначе cocas скрывает часть секций друг от друга
    emitLine("asect 0");
    emitLine("__start: ext");
    emitLine("default_handler: ext");
    emitLine("dc __start, 0");
    emitLine("dc default_handler, 0");
    emitLine("dc default_handler, 0");
    emitLine("dc default_handler, 0");
    emitLine("dc default_handler, 0");
    emitLine("align 0x80");
    emitLine("");
    emitLine("rsect main");
    emitLine("");
    emitLabel("default_handler");
    emitLine("    halt");
    emitLine("");
    emitLabel("__start");
    emitLine("    jsr main");
    emitLine("    halt");
    emitLine("");
}

void CodeGenerator::emitGlobals(TranslationUnit& unit) {
    // Глобальные переменные идут после кода: в одном rsect это не ломает видимость меток
    for (auto& decl : unit.decls) {
        if (decl->kind == DeclKind::Var) {
            emitGlobalVar(static_cast<VarDecl&>(*decl));
        }
    }
}

void CodeGenerator::emitGlobalVar(VarDecl& decl) {
    // CdM-16 word-доступ требует четного адреса, поэтому int/pointer выравниваем
    if (decl.type->alignment() > 1) {
        emitLine("align 2");
    }
    emitLabel(decl.asmName);
    if (!decl.initializer) {
        emitLine("    ds " + std::to_string(decl.type->size()));
        emitLine("");
        return;
    }
    if (decl.type->isArray()) {
        // Глобальные массивы можно разложить в байты/слова только из constexpr-инициализаторов
        TypePtr elem = decl.type->element;
        std::size_t count = decl.type->arrayLength;
        std::vector<int> values;
        if (decl.initializer->kind == InitializerKind::String) {
            const auto& str = static_cast<const StringInitializer&>(*decl.initializer).value;
            for (char ch : str) {
                values.push_back(static_cast<int8_t>(ch));
            }
            values.push_back(0);
        } else if (decl.initializer->kind == InitializerKind::List) {
            const auto& list = static_cast<const ListInitializer&>(*decl.initializer);
            for (const auto& item : list.items) {
                if (item->kind != InitializerKind::Expr) {
                    throw std::runtime_error("Nested aggregate initializers are not supported for globals");
                }
                const auto& expr = static_cast<const ExprInitializer&>(*item).expr;
                values.push_back(static_cast<int>(expr->constValue));
            }
        } else {
            const auto& expr = static_cast<const ExprInitializer&>(*decl.initializer).expr;
            values.push_back(static_cast<int>(expr->constValue));
        }
        while (values.size() < count) {
            values.push_back(0);
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (elem->kind == TypeKind::Char) {
                emitLine("    db " + std::to_string(static_cast<int8_t>(values[i])));
            } else {
                if (i != 0 && elem->alignment() > 1) {
                    emitLine("align 2");
                }
                emitLine("    dw " + std::to_string(static_cast<int16_t>(values[i])));
            }
        }
        emitLine("");
        return;
    }
    const auto& expr = static_cast<const ExprInitializer&>(*decl.initializer).expr;
    if (decl.type->kind == TypeKind::Char) {
        emitLine("    db " + std::to_string(static_cast<int8_t>(expr->constValue)));
    } else {
        emitLine("    dw " + std::to_string(static_cast<int16_t>(expr->constValue)));
    }
    emitLine("");
}

void CodeGenerator::emitStringLiterals() {
    // Строковые литералы становятся обычными zero-terminated byte arrays в конце rsect
    for (const auto& [label, value] : stringLiterals_) {
        emitLine("align 2");
        emitLabel(label);
        for (char ch : value) {
            emitLine("    db " + std::to_string(static_cast<int8_t>(ch)));
        }
        emitLine("    db 0");
        emitLine("");
    }
}

void CodeGenerator::collectLocals(Stmt& stmt, std::vector<VarDecl*>& locals) {
    // Локалы собираются заранее, чтобы один раз посчитать размер кадра функции
    switch (stmt.kind) {
    case StmtKind::Block: {
        auto& block = static_cast<BlockStmt&>(stmt);
        for (auto& item : block.items) {
            collectLocals(*item, locals);
        }
        break;
    }
    case StmtKind::Decl: {
        auto& declStmt = static_cast<DeclStmt&>(stmt);
        for (auto& decl : declStmt.decls) {
            locals.push_back(decl.get());
        }
        break;
    }
    case StmtKind::If: {
        auto& ifStmt = static_cast<IfStmt&>(stmt);
        collectLocals(*ifStmt.thenStmt, locals);
        if (ifStmt.elseStmt) {
            collectLocals(*ifStmt.elseStmt, locals);
        }
        break;
    }
    case StmtKind::While:
        collectLocals(*static_cast<WhileStmt&>(stmt).body, locals);
        break;
    case StmtKind::For: {
        auto& forStmt = static_cast<ForStmt&>(stmt);
        if (forStmt.init) {
            collectLocals(*forStmt.init, locals);
        }
        collectLocals(*forStmt.body, locals);
        break;
    }
    default:
        break;
    }
}

void CodeGenerator::layoutFunction(FunctionDecl& function) {
    // Кадр ABI: сохраненный fp и return PC сверху, аргументы выше fp, локалы ниже fp
    int paramOffset = 4;
    for (auto& param : function.params) {
        param->frameOffset = paramOffset;
        param->stackSize = 2;
        param->alignment = 2;
        paramOffset += 2;
    }
    std::vector<VarDecl*> locals;
    collectLocals(*function.body, locals);
    int current = 0;
    for (VarDecl* local : locals) {
        local->stackSize = std::max<std::size_t>(local->type->size(), local->type->isArray() ? local->type->size() : 0);
        local->alignment = local->type->alignment();
        current += static_cast<int>(local->stackSize);
        current = alignTo(current, static_cast<int>(local->alignment));
        local->frameOffset = -current;
    }
    function.frameSize = alignTo(current, 2);
}

std::string CodeGenerator::registerName(int reg) const {
    return "r" + std::to_string(reg);
}

int CodeGenerator::acquireReg(FunctionContext& ctx) {
    // r7 не участвует в allocator, потому что он всегда frame pointer
    for (int reg = 0; reg <= 6; ++reg) {
        if (!ctx.regUsed[reg]) {
            ctx.regUsed[reg] = true;
            return reg;
        }
    }
    throw std::runtime_error("Register pressure exceeded available CdM-16 registers");
}

void CodeGenerator::releaseReg(FunctionContext& ctx, int reg) {
    if (0 <= reg && reg <= 6) {
        ctx.regUsed[reg] = false;
    }
}

std::vector<int> CodeGenerator::usedRegs(const FunctionContext& ctx) const {
    std::vector<int> regs;
    for (int reg = 0; reg <= 6; ++reg) {
        if (ctx.regUsed[reg]) {
            regs.push_back(reg);
        }
    }
    return regs;
}

void CodeGenerator::emitLine(const std::string& line) {
    lines_.push_back(line);
}

void CodeGenerator::emitLabel(const std::string& label) {
    lines_.push_back(label + ">");
}

std::string CodeGenerator::newLabel(FunctionContext& ctx, const std::string& prefix) {
    return "__c2cdm_" + ctx.function->name + "_" + prefix + "_" + std::to_string(ctx.labelCounter++);
}

bool CodeGenerator::isSmallImm(int64_t value) const {
    return -64 <= value && value <= 63;
}

bool CodeGenerator::isWordFrameOffset(int offset) const {
    return offset % 2 == 0 && -128 <= offset && offset < 128;
}

bool CodeGenerator::isByteFrameOffset(int offset) const {
    return -64 <= offset && offset < 64;
}

int CodeGenerator::typeStepSize(const TypePtr& type) const {
    // Для арифметики указателей шаг берется из типа элемента, а не из размера самого pointer
    if (type->isPointer()) {
        return static_cast<int>(type->element->size());
    }
    return static_cast<int>(type->size());
}

void CodeGenerator::emitMoveIfNeeded(int srcReg, int destReg) {
    if (srcReg != destReg) {
        emitLine("    move " + registerName(srcReg) + ", " + registerName(destReg));
    }
}

std::string CodeGenerator::ensureStringLabel(StringLiteralExpr& expr) {
    // Один AST-узел строкового литерала получает стабильную метку при первом использовании
    if (expr.label.empty()) {
        expr.label = "__c2cdm_str_" + std::to_string(stringCounter_++);
        stringLiterals_.push_back({expr.label, expr.value});
    }
    return expr.label;
}

void CodeGenerator::emitLoadAddress(FunctionContext& ctx, const Address& address, int destReg) {
    // Address описывает lvalue; здесь он превращается в фактический адрес в регистре
    switch (address.kind) {
    case AddressKind::Global:
        emitLine("    ldi " + registerName(destReg) + ", " + address.label);
        break;
    case AddressKind::Frame:
        emitLine("    move r7, " + registerName(destReg));
        if (address.frameOffset != 0) {
            if (isSmallImm(address.frameOffset)) {
                if (address.frameOffset > 0) {
                    emitLine("    add " + registerName(destReg) + ", " + std::to_string(address.frameOffset));
                } else {
                    emitLine("    sub " + registerName(destReg) + ", " + std::to_string(-address.frameOffset));
                }
            } else {
                int temp = acquireReg(ctx);
                emitLine("    ldi " + registerName(temp) + ", " + std::to_string(address.frameOffset));
                emitLine("    add " + registerName(destReg) + ", " + registerName(temp) + ", " + registerName(destReg));
                releaseReg(ctx, temp);
            }
        }
        break;
    case AddressKind::Register:
        emitMoveIfNeeded(address.reg, destReg);
        break;
    }
}

CodeGenerator::Address CodeGenerator::emitAddress(FunctionContext& ctx, Expr& expr) {
    // Эта функция нужна только для lvalue: переменная, *ptr или arr[index]
    switch (expr.kind) {
    case ExprKind::Name: {
        auto& name = static_cast<NameExpr&>(expr);
        if (name.target->kind == DeclKind::Function) {
            Address address;
            address.kind = AddressKind::Global;
            address.label = name.target->asmName;
            address.type = name.target->type;
            return address;
        }
        auto& var = static_cast<VarDecl&>(*name.target);
        Address address;
        address.type = var.type;
        if (var.isGlobal) {
            address.kind = AddressKind::Global;
            address.label = var.asmName;
        } else {
            address.kind = AddressKind::Frame;
            address.frameOffset = var.frameOffset;
        }
        return address;
    }
    case ExprKind::Unary: {
        auto& unary = static_cast<UnaryExpr&>(expr);
        if (unary.op == UnaryOp::Dereference) {
            // Значение указателя уже является адресом, по которому потом будет load/store
            Value ptr = emitValue(ctx, *unary.operand);
            ptr = materialize(ctx, ptr);
            Address address;
            address.kind = AddressKind::Register;
            address.reg = ptr.reg;
            address.type = expr.type;
            return address;
        }
        break;
    }
    case ExprKind::Index: {
        auto& indexExpr = static_cast<IndexExpr&>(expr);
        // Индекс масштабируется размером элемента: char = 1 byte, int/pointer = 2 bytes
        Value base = emitValue(ctx, *indexExpr.base);
        base = materialize(ctx, base);
        Value index = emitValue(ctx, *indexExpr.index);
        index = materialize(ctx, index);
        int step = static_cast<int>(expr.type->size());
        if (step == 2) {
            emitShiftConst(ctx, "shl", index.reg, 1);
        }
        emitLine("    add " + registerName(base.reg) + ", " + registerName(index.reg) + ", " + registerName(base.reg));
        releaseReg(ctx, index.reg);
        Address address;
        address.kind = AddressKind::Register;
        address.reg = base.reg;
        address.type = expr.type;
        return address;
    }
    default:
        break;
    }
    throw std::runtime_error("Expression is not an addressable lvalue");
}

CodeGenerator::Value CodeGenerator::materialize(FunctionContext& ctx, Value value) {
    // Константы держим "лениво", пока инструкция не потребует настоящий регистр
    if (!value.isConst) {
        return value;
    }
    int reg = acquireReg(ctx);
    emitLine("    ldi " + registerName(reg) + ", " + std::to_string(static_cast<int16_t>(value.constValue)));
    value.reg = reg;
    value.isConst = false;
    return value;
}

void CodeGenerator::release(FunctionContext& ctx, Value value) {
    if (!value.isConst && value.reg >= 0) {
        releaseReg(ctx, value.reg);
    }
}

CodeGenerator::Value CodeGenerator::loadFromAddress(FunctionContext& ctx, const Address& address, const TypePtr& valueType) {
    // Массив в value context распадается в адрес первого элемента
    Value value;
    value.type = valueType;
    int reg = acquireReg(ctx);
    value.reg = reg;
    if (valueType->isArray()) {
        emitLoadAddress(ctx, address, reg);
        return value;
    }
    if (address.kind == AddressKind::Frame) {
        // Короткие fp-relative инструкции компактнее обычного ldi+ldw/ldb
        if (isCharLike(valueType) && isByteFrameOffset(address.frameOffset)) {
            emitLine("    lssb " + registerName(reg) + ", " + std::to_string(address.frameOffset));
            return value;
        }
        if (!isCharLike(valueType) && isWordFrameOffset(address.frameOffset)) {
            emitLine("    lsw " + registerName(reg) + ", " + std::to_string(address.frameOffset));
            return value;
        }
    }
    emitLoadAddress(ctx, address, reg);
    if (isCharLike(valueType)) {
        emitLine("    ldsb " + registerName(reg) + ", " + registerName(reg));
    } else {
        emitLine("    ldw " + registerName(reg) + ", " + registerName(reg));
    }
    return value;
}

void CodeGenerator::storeToAddress(FunctionContext& ctx, const Address& address, const TypePtr& valueType, Value value) {
    // char store пишет только младший байт, затем возвращает знаково расширенное значение
    bool releaseMaterializedValue = value.isConst;
    value = materialize(ctx, value);
    if (address.kind == AddressKind::Frame) {
        if (isCharLike(valueType) && isByteFrameOffset(address.frameOffset)) {
            emitLine("    ssb " + registerName(value.reg) + ", " + std::to_string(address.frameOffset));
            emitLine("    sxt " + registerName(value.reg) + ", " + registerName(value.reg));
            if (releaseMaterializedValue) {
                releaseReg(ctx, value.reg);
            }
            return;
        }
        if (!isCharLike(valueType) && isWordFrameOffset(address.frameOffset)) {
            emitLine("    ssw " + registerName(value.reg) + ", " + std::to_string(address.frameOffset));
            if (releaseMaterializedValue) {
                releaseReg(ctx, value.reg);
            }
            return;
        }
    }
    int addrReg = value.reg;
    if (address.kind == AddressKind::Register && address.reg != value.reg) {
        addrReg = address.reg;
    } else if (address.kind != AddressKind::Register) {
        addrReg = acquireReg(ctx);
        emitLoadAddress(ctx, address, addrReg);
    }
    if (isCharLike(valueType)) {
        emitLine("    stb " + registerName(addrReg) + ", " + registerName(value.reg));
        emitLine("    sxt " + registerName(value.reg) + ", " + registerName(value.reg));
    } else {
        emitLine("    stw " + registerName(addrReg) + ", " + registerName(value.reg));
    }
    if (address.kind != AddressKind::Register) {
        releaseReg(ctx, addrReg);
    }
    if (releaseMaterializedValue) {
        releaseReg(ctx, value.reg);
    }
}

bool CodeGenerator::exprHasCall(const Expr& expr) const {
    // Используется для выбора порядка вычислений: call может уничтожить временные регистры
    switch (expr.kind) {
    case ExprKind::Call:
        return true;
    case ExprKind::Unary:
        return exprHasCall(*static_cast<const UnaryExpr&>(expr).operand);
    case ExprKind::Binary:
        return exprHasCall(*static_cast<const BinaryExpr&>(expr).left) ||
               exprHasCall(*static_cast<const BinaryExpr&>(expr).right);
    case ExprKind::Index:
        return exprHasCall(*static_cast<const IndexExpr&>(expr).base) ||
               exprHasCall(*static_cast<const IndexExpr&>(expr).index);
    case ExprKind::SizeofExpr:
        return false;
    default:
        return false;
    }
}

int CodeGenerator::exprWeight(const Expr& expr) const {
    // Простая эвристика: более "тяжелую" сторону выражения лучше вычислять раньше
    switch (expr.kind) {
    case ExprKind::IntLiteral:
    case ExprKind::StringLiteral:
    case ExprKind::Name:
    case ExprKind::SizeofType:
    case ExprKind::SizeofExpr:
        return 1;
    case ExprKind::Unary:
        return exprWeight(*static_cast<const UnaryExpr&>(expr).operand);
    case ExprKind::Call:
        return 3;
    case ExprKind::Index:
        return 2 + std::max(exprWeight(*static_cast<const IndexExpr&>(expr).base),
                            exprWeight(*static_cast<const IndexExpr&>(expr).index));
    case ExprKind::Binary: {
        const auto& bin = static_cast<const BinaryExpr&>(expr);
        int lhs = exprWeight(*bin.left);
        int rhs = exprWeight(*bin.right);
        if (lhs == rhs) {
            return lhs + 1;
        }
        return std::max(lhs, rhs);
    }
    }
    return 1;
}

std::pair<CodeGenerator::Value, CodeGenerator::Value> CodeGenerator::emitOrderedPair(FunctionContext& ctx, Expr& first, Expr& second) {
    // Если второй операнд содержит вызов или регистры кончаются, первый временно spill'ится
    Value firstValue = emitValue(ctx, first);
    bool spillFirst = !firstValue.isConst && (exprHasCall(second) || usedRegs(ctx).size() >= 7);
    if (spillFirst) {
        firstValue = materialize(ctx, firstValue);
        emitLine("    push " + registerName(firstValue.reg));
        releaseReg(ctx, firstValue.reg);
    }
    Value secondValue = emitValue(ctx, second);
    if (spillFirst) {
        int reg = acquireReg(ctx);
        emitLine("    pop " + registerName(reg));
        firstValue.reg = reg;
        firstValue.isConst = false;
    }
    return {firstValue, secondValue};
}

void CodeGenerator::emitShiftConst(FunctionContext& ctx, const std::string& mnemonic, int reg, int amount) {
    // CdM-16 умеет immediate shift только на 1..8, поэтому большие сдвиги режутся на куски
    while (amount > 0) {
        int chunk = std::min(amount, 8);
        emitLine("    " + mnemonic + " " + registerName(reg) + ", " + registerName(reg) + ", " + std::to_string(chunk));
        amount -= chunk;
    }
    (void)ctx;
}

CodeGenerator::Value CodeGenerator::callHelper(FunctionContext& ctx, const std::string& helperName, Value lhs, Value rhs, const TypePtr& resultType) {
    // Arithmetic helpers используют тот же ABI: аргументы на стеке, результат в r0
    lhs = materialize(ctx, lhs);
    rhs = materialize(ctx, rhs);
    emitLine("    push " + registerName(rhs.reg));
    emitLine("    push " + registerName(lhs.reg));
    releaseReg(ctx, rhs.reg);
    releaseReg(ctx, lhs.reg);
    emitLine("    jsr " + helperName);
    emitLine("    addsp 4");
    Value result;
    result.type = resultType;
    if (ctx.regUsed[0]) {
        emitLine("    push r0");
        int reg = acquireReg(ctx);
        emitLine("    pop " + registerName(reg));
        result.reg = reg;
    } else {
        ctx.regUsed[0] = true;
        result.reg = 0;
    }
    return result;
}

void CodeGenerator::emitPushValue(FunctionContext& ctx, Value value) {
    value = materialize(ctx, value);
    emitLine("    push " + registerName(value.reg));
    releaseReg(ctx, value.reg);
}

void CodeGenerator::emitFunctionCallRaw(FunctionContext& ctx, const std::string& name, int argBytes) {
    // Низкоуровневый вызов helper'а, когда аргументы уже лежат на стеке
    std::vector<int> live = usedRegs(ctx);
    for (int reg : live) {
        emitLine("    push " + registerName(reg));
        releaseReg(ctx, reg);
    }
    emitLine("    jsr " + name);
    if (argBytes > 0) {
        emitLine("    addsp " + std::to_string(argBytes));
    }
    if (!live.empty()) {
        emitLine("    push r0");
        for (auto it = live.rbegin(); it != live.rend(); ++it) {
            emitLine("    pop " + registerName(*it));
            ctx.regUsed[*it] = true;
        }
        int reg = acquireReg(ctx);
        emitLine("    pop " + registerName(reg));
        if (reg != 0) {
            emitMoveIfNeeded(reg, 0);
            releaseReg(ctx, reg);
            ctx.regUsed[0] = true;
        } else {
            ctx.regUsed[0] = true;
        }
    } else {
        ctx.regUsed[0] = true;
    }
}

CodeGenerator::Value CodeGenerator::emitCall(FunctionContext& ctx, CallExpr& expr) {
    // Вызов может испортить r0-r6, поэтому живые регистры временно сохраняются на стеке
    std::vector<int> live = usedRegs(ctx);
    for (int reg : live) {
        emitLine("    push " + registerName(reg));
        releaseReg(ctx, reg);
    }

    int argBytes = 0;
    for (auto it = expr.args.rbegin(); it != expr.args.rend(); ++it) {
        Value arg = emitValue(ctx, **it);
        emitPushValue(ctx, arg);
        argBytes += 2;
    }
    if (!expr.directTarget) {
        throw std::runtime_error("Indirect calls are not supported in this compiler");
    }
    std::string targetLabel = expr.directTarget->asmName;
    if (expr.directTarget->isBuiltin) {
        // printf/scanf имеют два варианта helper'а, потому что поддерживают 1 или 2 аргумента
        if ((expr.directTarget->name == "printf" || expr.directTarget->name == "scanf") &&
            (expr.args.size() == 1 || expr.args.size() == 2)) {
            std::string arityName = expr.directTarget->name + std::to_string(expr.args.size());
            usedBuiltinNames_.insert(arityName);
            targetLabel = "__c2cdm_builtin_" + arityName;
        } else {
            usedBuiltinNames_.insert(expr.directTarget->name);
        }
    }
    emitLine("    jsr " + targetLabel);
    if (argBytes > 0) {
        emitLine("    addsp " + std::to_string(argBytes));
    }

    bool hasResult = !expr.type->isVoid();
    int resultReg = -1;
    if (hasResult && !live.empty()) {
        // Результат нельзя оставить в r0, если r0 был сохраненным live-регистром
        for (int reg = 0; reg <= 6; ++reg) {
            if (std::find(live.begin(), live.end(), reg) == live.end()) {
                resultReg = reg;
                break;
            }
        }
        if (resultReg < 0) {
            throw std::runtime_error("Register pressure around function call is too high");
        }
        ctx.regUsed[resultReg] = true;
        emitMoveIfNeeded(0, resultReg);
    }
    for (auto it = live.rbegin(); it != live.rend(); ++it) {
        emitLine("    pop " + registerName(*it));
        ctx.regUsed[*it] = true;
    }

    Value result;
    result.type = expr.type;
    if (!hasResult) {
        return result;
    }
    if (!live.empty()) {
        result.reg = resultReg;
    } else if (ctx.regUsed[0]) {
        emitLine("    push r0");
        int reg = acquireReg(ctx);
        emitLine("    pop " + registerName(reg));
        result.reg = reg;
    } else {
        ctx.regUsed[0] = true;
        result.reg = 0;
    }
    return result;
}

CodeGenerator::Value CodeGenerator::emitShiftValue(FunctionContext& ctx, BinaryExpr& expr, const std::string& helperName, const std::string& mnemonic) {
    // Константный shift инлайнится, переменный уходит в helper
    auto pair = emitOrderedPair(ctx, *expr.left, *expr.right);
    Value lhs = pair.first;
    Value rhs = pair.second;
    if (rhs.isConst) {
        lhs = materialize(ctx, lhs);
        int amount = static_cast<int>(rhs.constValue & 0x1f);
        emitShiftConst(ctx, mnemonic, lhs.reg, amount);
        release(ctx, rhs);
        lhs.type = expr.type;
        return lhs;
    }
    if (helperName == "__c2cdm_shl16") {
        needShlHelper_ = true;
    } else if (helperName == "__c2cdm_shr16") {
        needShrHelper_ = true;
    } else {
        needShraHelper_ = true;
    }
    return callHelper(ctx, helperName, lhs, rhs, expr.type);
}

CodeGenerator::Value CodeGenerator::emitComparisonValue(FunctionContext& ctx, BinaryExpr& expr) {
    // Если boolean нужен как значение, ветвление материализуется в 0 или 1
    int reg = acquireReg(ctx);
    std::string trueLabel = newLabel(ctx, "cmp_true");
    std::string falseLabel = newLabel(ctx, "cmp_false");
    std::string endLabel = newLabel(ctx, "cmp_end");
    emitCondition(ctx, expr, trueLabel, falseLabel);
    emitLabel(trueLabel);
    emitLine("    ldi " + registerName(reg) + ", 1");
    emitBranch("br", endLabel);
    emitLabel(falseLabel);
    emitLine("    ldi " + registerName(reg) + ", 0");
    emitLabel(endLabel);
    Value value;
    value.type = types_.intType();
    value.reg = reg;
    return value;
}

CodeGenerator::Value CodeGenerator::emitLogicalValue(FunctionContext& ctx, BinaryExpr& expr) {
    return emitComparisonValue(ctx, expr);
}

CodeGenerator::Value CodeGenerator::emitAssignment(FunctionContext& ctx, BinaryExpr& expr) {
    // Присваивание сначала получает адрес lhs, потому что rhs может быть сложным выражением
    Address address = emitAddress(ctx, *expr.left);
    TypePtr targetType = expr.left->type;

    BinaryOp basicOp = expr.op;
    if (isCompoundAssignment(expr.op)) {
        // Составное присваивание сводится к "прочитать lhs, применить оператор, записать назад"
        basicOp = BinaryOp::Add;
        switch (expr.op) {
        case BinaryOp::AddAssign: basicOp = BinaryOp::Add; break;
        case BinaryOp::SubAssign: basicOp = BinaryOp::Sub; break;
        case BinaryOp::MulAssign: basicOp = BinaryOp::Mul; break;
        case BinaryOp::DivAssign: basicOp = BinaryOp::Div; break;
        case BinaryOp::ModAssign: basicOp = BinaryOp::Mod; break;
        case BinaryOp::ShlAssign: basicOp = BinaryOp::Shl; break;
        case BinaryOp::ShrAssign: basicOp = BinaryOp::Shr; break;
        case BinaryOp::AndAssign: basicOp = BinaryOp::BitAnd; break;
        case BinaryOp::XorAssign: basicOp = BinaryOp::BitXor; break;
        case BinaryOp::OrAssign: basicOp = BinaryOp::BitOr; break;
        default: break;
        }
    }

    Value result;
    if (expr.op == BinaryOp::Assign) {
        result = emitValue(ctx, *expr.right);
    } else {
        Value leftValue = loadFromAddress(ctx, address, targetType);
        Value rhs = emitValue(ctx, *expr.right);
        BinaryExpr fake(expr.location, basicOp, nullptr, nullptr);
        fake.type = targetType->isPointer() ? targetType : types_.intType();
        fake.left.reset();
        fake.right.reset();
        result = leftValue;
        if (basicOp == BinaryOp::Add || basicOp == BinaryOp::Sub) {
            if (targetType->isPointer()) {
                // p += n масштабируется размером элемента, как в C
                rhs = materialize(ctx, rhs);
                if (typeStepSize(targetType) == 2) {
                    emitShiftConst(ctx, "shl", rhs.reg, 1);
                }
                result = materialize(ctx, leftValue);
                emitLine("    " + std::string(basicOp == BinaryOp::Add ? "add " : "sub ") + registerName(result.reg) +
                         ", " + registerName(rhs.reg) + ", " + registerName(result.reg));
                release(ctx, rhs);
            } else {
                result = materialize(ctx, leftValue);
                rhs = materialize(ctx, rhs);
                emitLine("    " + std::string(basicOp == BinaryOp::Add ? "add " : "sub ") + registerName(result.reg) +
                         ", " + registerName(rhs.reg) + ", " + registerName(result.reg));
                release(ctx, rhs);
            }
        } else if (basicOp == BinaryOp::Mul) {
            needMulHelper_ = true;
            result = callHelper(ctx, "__mul16", leftValue, rhs, targetType);
        } else if (basicOp == BinaryOp::Div) {
            needDivHelper_ = true;
            result = callHelper(ctx, "__div16", leftValue, rhs, targetType);
        } else if (basicOp == BinaryOp::Mod) {
            needModHelper_ = true;
            result = callHelper(ctx, "__mod16", leftValue, rhs, targetType);
        } else if (basicOp == BinaryOp::Shl) {
            result = leftValue;
            result = materialize(ctx, leftValue);
            if (rhs.isConst) {
                emitShiftConst(ctx, "shl", result.reg, static_cast<int>(rhs.constValue & 0x1f));
            } else {
                rhs = materialize(ctx, rhs);
                needShlHelper_ = true;
                result = callHelper(ctx, "__c2cdm_shl16", result, rhs, targetType);
            }
        } else if (basicOp == BinaryOp::Shr) {
            result = materialize(ctx, leftValue);
            if (rhs.isConst) {
                emitShiftConst(ctx, "shra", result.reg, static_cast<int>(rhs.constValue & 0x1f));
            } else {
                rhs = materialize(ctx, rhs);
                needShraHelper_ = true;
                result = callHelper(ctx, "__c2cdm_shra16", result, rhs, targetType);
            }
        } else {
            result = materialize(ctx, leftValue);
            rhs = materialize(ctx, rhs);
            std::string mnemonic;
            switch (basicOp) {
            case BinaryOp::BitAnd: mnemonic = "and"; break;
            case BinaryOp::BitXor: mnemonic = "xor"; break;
            case BinaryOp::BitOr: mnemonic = "or"; break;
            default: throw std::runtime_error("Unsupported compound assignment");
            }
            emitLine("    " + mnemonic + " " + registerName(result.reg) + ", " + registerName(rhs.reg) + ", " + registerName(result.reg));
            release(ctx, rhs);
        }
    }

    storeToAddress(ctx, address, targetType, result);
    if (address.kind == AddressKind::Register) {
        releaseReg(ctx, address.reg);
    }
    result.type = targetType;
    return result;
}

CodeGenerator::Value CodeGenerator::emitIncDec(FunctionContext& ctx, UnaryExpr& expr, bool isInc, bool isPost) {
    // Для post-inc/post-dec возвращаем старое значение, но в память записываем новое
    Address address = emitAddress(ctx, *expr.operand);
    Value current = loadFromAddress(ctx, address, expr.type);
    current = materialize(ctx, current);
    Value original = current;
    if (isPost) {
        int copy = acquireReg(ctx);
        emitLine("    move " + registerName(current.reg) + ", " + registerName(copy));
        original.reg = copy;
        original.isConst = false;
    }
    int step = expr.type->isPointer() ? typeStepSize(expr.type) : 1;
    if (step == 1) {
        emitLine("    " + std::string(isInc ? "add " : "sub ") + registerName(current.reg) + ", 1");
    } else if (step == 2) {
        emitLine("    " + std::string(isInc ? "add " : "sub ") + registerName(current.reg) + ", 2");
    } else {
        throw std::runtime_error("Unsupported increment element size");
    }
    storeToAddress(ctx, address, expr.type, current);
    if (address.kind == AddressKind::Register) {
        releaseReg(ctx, address.reg);
    }
    if (isPost) {
        release(ctx, current);
        original.type = expr.type;
        return original;
    }
    current.type = expr.type;
    return current;
}

CodeGenerator::Value CodeGenerator::emitBinaryValue(FunctionContext& ctx, BinaryExpr& expr) {
    // Часть операторов имеет отдельный путь: присваивания, short-circuit и сравнения
    if (isAssignment(expr.op)) {
        return emitAssignment(ctx, expr);
    }
    if (expr.op == BinaryOp::LogicalAnd || expr.op == BinaryOp::LogicalOr) {
        return emitLogicalValue(ctx, expr);
    }
    if (expr.op == BinaryOp::Eq || expr.op == BinaryOp::Ne || expr.op == BinaryOp::Lt || expr.op == BinaryOp::Le ||
        expr.op == BinaryOp::Gt || expr.op == BinaryOp::Ge) {
        return emitComparisonValue(ctx, expr);
    }
    if (expr.op == BinaryOp::Shl) {
        return emitShiftValue(ctx, expr, "__c2cdm_shl16", "shl");
    }
    if (expr.op == BinaryOp::Shr) {
        return emitShiftValue(ctx, expr, "__c2cdm_shra16", "shra");
    }

    bool rightFirst = exprWeight(*expr.right) > exprWeight(*expr.left) || exprHasCall(*expr.right);
    // Порядок вычисления выбирается так, чтобы реже делать spill на маленьком наборе регистров
    std::pair<Value, Value> pair = rightFirst ? emitOrderedPair(ctx, *expr.right, *expr.left)
                                              : emitOrderedPair(ctx, *expr.left, *expr.right);
    Value lhs = rightFirst ? pair.second : pair.first;
    Value rhs = rightFirst ? pair.first : pair.second;

    if (expr.op == BinaryOp::Add || expr.op == BinaryOp::Sub) {
        if (expr.left->type->isPointer() || expr.right->type->isPointer()) {
            // Указательная арифметика обрабатывается отдельно от обычного int + int
            bool lhsPointer = expr.left->type->isPointer() || expr.left->type->isArray();
            if (lhsPointer && (expr.op == BinaryOp::Add || expr.op == BinaryOp::Sub) &&
                (expr.right->type->isInteger())) {
                lhs = materialize(ctx, lhs);
                rhs = materialize(ctx, rhs);
                if (typeStepSize(expr.left->type) == 2) {
                    emitShiftConst(ctx, "shl", rhs.reg, 1);
                }
                emitLine("    " + std::string(expr.op == BinaryOp::Add ? "add " : "sub ") + registerName(lhs.reg) +
                         ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
                release(ctx, rhs);
                lhs.type = expr.type;
                return lhs;
            }
            if (expr.op == BinaryOp::Add && (expr.left->type->isInteger()) && (expr.right->type->isPointer() || expr.right->type->isArray())) {
                std::swap(lhs, rhs);
                lhs = materialize(ctx, lhs);
                rhs = materialize(ctx, rhs);
                if (typeStepSize(expr.right->type) == 2) {
                    emitShiftConst(ctx, "shl", lhs.reg, 1);
                }
                emitLine("    add " + registerName(rhs.reg) + ", " + registerName(lhs.reg) + ", " + registerName(rhs.reg));
                release(ctx, lhs);
                rhs.type = expr.type;
                return rhs;
            }
            lhs = materialize(ctx, lhs);
            rhs = materialize(ctx, rhs);
            emitLine("    sub " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
            if (typeStepSize(expr.left->type) == 2) {
                emitShiftConst(ctx, "shra", lhs.reg, 1);
            }
            release(ctx, rhs);
            lhs.type = expr.type;
            return lhs;
        }
    }

    if (expr.op == BinaryOp::Mul) {
        // Простые случаи умножения инлайним, остальное уходит в __mul16
        if (rhs.isConst && rhs.constValue == 0) {
            release(ctx, lhs);
            return Value{expr.type, -1, true, 0};
        }
        if (rhs.isConst && rhs.constValue == 1) {
            release(ctx, rhs);
            lhs.type = expr.type;
            return lhs;
        }
        if (rhs.isConst && rhs.constValue == -1) {
            lhs = materialize(ctx, lhs);
            emitLine("    neg " + registerName(lhs.reg) + ", " + registerName(lhs.reg));
            release(ctx, rhs);
            lhs.type = expr.type;
            return lhs;
        }
        needMulHelper_ = true;
        return callHelper(ctx, "__mul16", lhs, rhs, expr.type);
    }
    if (expr.op == BinaryOp::Div) {
        // Деление дорогое, но /1 и /-1 не требуют helper'а
        if (rhs.isConst && rhs.constValue == 1) {
            release(ctx, rhs);
            lhs.type = expr.type;
            return lhs;
        }
        if (rhs.isConst && rhs.constValue == -1) {
            lhs = materialize(ctx, lhs);
            emitLine("    neg " + registerName(lhs.reg) + ", " + registerName(lhs.reg));
            release(ctx, rhs);
            lhs.type = expr.type;
            return lhs;
        }
        needDivHelper_ = true;
        return callHelper(ctx, "__div16", lhs, rhs, expr.type);
    }
    if (expr.op == BinaryOp::Mod) {
        needModHelper_ = true;
        return callHelper(ctx, "__mod16", lhs, rhs, expr.type);
    }

    lhs = materialize(ctx, lhs);
    rhs = materialize(ctx, rhs);
    switch (expr.op) {
    case BinaryOp::Add:
        emitLine("    add " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
        break;
    case BinaryOp::Sub:
        emitLine("    sub " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
        break;
    case BinaryOp::BitAnd:
        emitLine("    and " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
        break;
    case BinaryOp::BitXor:
        emitLine("    xor " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
        break;
    case BinaryOp::BitOr:
        emitLine("    or " + registerName(lhs.reg) + ", " + registerName(rhs.reg) + ", " + registerName(lhs.reg));
        break;
    default:
        throw std::runtime_error("Unsupported binary expression");
    }
    release(ctx, rhs);
    lhs.type = expr.type;
    return lhs;
}

CodeGenerator::Value CodeGenerator::emitValue(FunctionContext& ctx, Expr& expr) {
    // Основной вход генерации выражений: на выходе Value с типом и местом хранения
    if (expr.isConstexpr && expr.kind != ExprKind::StringLiteral && !expr.isLValue &&
        expr.kind != ExprKind::Name && expr.kind != ExprKind::Index) {
        Value value;
        value.type = expr.type;
        value.isConst = true;
        value.constValue = static_cast<int16_t>(expr.constValue);
        return value;
    }
    switch (expr.kind) {
    case ExprKind::IntLiteral: {
        Value value;
        value.type = expr.type;
        value.isConst = true;
        value.constValue = static_cast<int16_t>(static_cast<IntLiteralExpr&>(expr).value);
        return value;
    }
    case ExprKind::StringLiteral: {
        // Строковый литерал в выражении является указателем на свою метку
        auto& str = static_cast<StringLiteralExpr&>(expr);
        Value value;
        value.type = types_.pointerTo(types_.charType());
        value.reg = acquireReg(ctx);
        emitLine("    ldi " + registerName(value.reg) + ", " + ensureStringLabel(str));
        return value;
    }
    case ExprKind::Name: {
        // Имя функции превращается в адрес, имя переменной загружается из памяти
        auto& name = static_cast<NameExpr&>(expr);
        if (name.target->kind == DeclKind::Function) {
            Value value;
            value.type = types_.pointerTo(name.target->type);
            value.reg = acquireReg(ctx);
            emitLine("    ldi " + registerName(value.reg) + ", " + name.target->asmName);
            return value;
        }
        return loadFromAddress(ctx, emitAddress(ctx, expr), expr.type);
    }
    case ExprKind::Unary: {
        auto& unary = static_cast<UnaryExpr&>(expr);
        switch (unary.op) {
        case UnaryOp::Plus:
            return emitValue(ctx, *unary.operand);
        case UnaryOp::Minus: {
            Value value = emitValue(ctx, *unary.operand);
            value = materialize(ctx, value);
            emitLine("    neg " + registerName(value.reg) + ", " + registerName(value.reg));
            value.type = expr.type;
            return value;
        }
        case UnaryOp::BitNot: {
            Value value = emitValue(ctx, *unary.operand);
            value = materialize(ctx, value);
            emitLine("    not " + registerName(value.reg) + ", " + registerName(value.reg));
            value.type = expr.type;
            return value;
        }
        case UnaryOp::LogicalNot: {
            // !x удобнее генерировать через условные ветки, чтобы не зависеть от флагов после move
            int reg = acquireReg(ctx);
            std::string trueLabel = newLabel(ctx, "not_true");
            std::string falseLabel = newLabel(ctx, "not_false");
            std::string endLabel = newLabel(ctx, "not_end");
            emitCondition(ctx, *unary.operand, falseLabel, trueLabel);
            emitLabel(trueLabel);
            emitLine("    ldi " + registerName(reg) + ", 1");
            emitBranch("br", endLabel);
            emitLabel(falseLabel);
            emitLine("    ldi " + registerName(reg) + ", 0");
            emitLabel(endLabel);
            Value value;
            value.type = expr.type;
            value.reg = reg;
            return value;
        }
        case UnaryOp::AddressOf: {
            // &expr не читает значение, а возвращает адрес lvalue
            Address address = emitAddress(ctx, *unary.operand);
            Value value;
            value.type = expr.type;
            value.reg = acquireReg(ctx);
            emitLoadAddress(ctx, address, value.reg);
            if (address.kind == AddressKind::Register) {
                releaseReg(ctx, address.reg);
            }
            return value;
        }
        case UnaryOp::Dereference: {
            Address address = emitAddress(ctx, expr);
            Value value = loadFromAddress(ctx, address, expr.type);
            if (address.kind == AddressKind::Register) {
                releaseReg(ctx, address.reg);
            }
            return value;
        }
        case UnaryOp::PreInc:
            return emitIncDec(ctx, unary, true, false);
        case UnaryOp::PreDec:
            return emitIncDec(ctx, unary, false, false);
        case UnaryOp::PostInc:
            return emitIncDec(ctx, unary, true, true);
        case UnaryOp::PostDec:
            return emitIncDec(ctx, unary, false, true);
        }
        break;
    }
    case ExprKind::Binary:
        return emitBinaryValue(ctx, static_cast<BinaryExpr&>(expr));
    case ExprKind::Call:
        return emitCall(ctx, static_cast<CallExpr&>(expr));
    case ExprKind::Index: {
        Address address = emitAddress(ctx, expr);
        Value value = loadFromAddress(ctx, address, expr.type);
        if (address.kind == AddressKind::Register) {
            releaseReg(ctx, address.reg);
        }
        return value;
    }
    case ExprKind::SizeofType:
    case ExprKind::SizeofExpr: {
        Value value;
        value.type = types_.intType();
        value.isConst = true;
        value.constValue = expr.constValue;
        return value;
    }
    }
    throw std::runtime_error("Unsupported expression kind in code generation");
}

void CodeGenerator::emitBranch(const std::string& mnemonic, const std::string& label) {
    emitLine("    " + mnemonic + " " + label);
}

void CodeGenerator::emitComparisonBranch(FunctionContext& ctx, BinaryExpr& expr, const std::string& trueLabel, const std::string& falseLabel) {
    bool rightFirst = exprWeight(*expr.right) > exprWeight(*expr.left) || exprHasCall(*expr.right);
    std::pair<Value, Value> pair = rightFirst ? emitOrderedPair(ctx, *expr.right, *expr.left)
                                              : emitOrderedPair(ctx, *expr.left, *expr.right);
    Value lhs = rightFirst ? pair.second : pair.first;
    Value rhs = rightFirst ? pair.first : pair.second;
    lhs = materialize(ctx, lhs);
    rhs = materialize(ctx, rhs);
    emitLine("    cmp " + registerName(lhs.reg) + ", " + registerName(rhs.reg));
    release(ctx, lhs);
    release(ctx, rhs);

    bool unsignedCmp = (expr.left->type->isPointer() || expr.right->type->isPointer() ||
                        expr.left->type->isArray() || expr.right->type->isArray());
    std::string branchTrue;
    switch (expr.op) {
    case BinaryOp::Eq: branchTrue = "beq"; break;
    case BinaryOp::Ne: branchTrue = "bne"; break;
    case BinaryOp::Lt: branchTrue = unsignedCmp ? "blo" : "blt"; break;
    case BinaryOp::Le: branchTrue = unsignedCmp ? "bls" : "ble"; break;
    case BinaryOp::Gt: branchTrue = unsignedCmp ? "bhi" : "bgt"; break;
    case BinaryOp::Ge: branchTrue = unsignedCmp ? "bhs" : "bge"; break;
    default:
        throw std::runtime_error("Invalid comparison operator");
    }
    emitBranch(branchTrue, trueLabel);
    emitBranch("br", falseLabel);
}

void CodeGenerator::emitCondition(FunctionContext& ctx, Expr& expr, const std::string& trueLabel, const std::string& falseLabel) {
    if (expr.kind == ExprKind::Unary && static_cast<UnaryExpr&>(expr).op == UnaryOp::LogicalNot) {
        emitCondition(ctx, *static_cast<UnaryExpr&>(expr).operand, falseLabel, trueLabel);
        return;
    }
    if (expr.kind == ExprKind::Binary) {
        auto& binary = static_cast<BinaryExpr&>(expr);
        if (binary.op == BinaryOp::LogicalAnd) {
            std::string mid = newLabel(ctx, "and_mid");
            emitCondition(ctx, *binary.left, mid, falseLabel);
            emitLabel(mid);
            emitCondition(ctx, *binary.right, trueLabel, falseLabel);
            return;
        }
        if (binary.op == BinaryOp::LogicalOr) {
            std::string mid = newLabel(ctx, "or_mid");
            emitCondition(ctx, *binary.left, trueLabel, mid);
            emitLabel(mid);
            emitCondition(ctx, *binary.right, trueLabel, falseLabel);
            return;
        }
        if (binary.op == BinaryOp::Eq || binary.op == BinaryOp::Ne || binary.op == BinaryOp::Lt || binary.op == BinaryOp::Le ||
            binary.op == BinaryOp::Gt || binary.op == BinaryOp::Ge) {
            emitComparisonBranch(ctx, binary, trueLabel, falseLabel);
            return;
        }
    }
    Value value = emitValue(ctx, expr);
    value = materialize(ctx, value);
    emitLine("    move " + registerName(value.reg) + ", " + registerName(value.reg));
    release(ctx, value);
    emitBranch("bnz", trueLabel);
    emitBranch("br", falseLabel);
}

void CodeGenerator::emitInitializerToVar(FunctionContext& ctx, VarDecl& decl, Initializer& init, int baseOffset) {
    if (decl.type->isArray()) {
        TypePtr elem = decl.type->element;
        std::size_t index = 0;
        if (init.kind == InitializerKind::String) {
            const auto& str = static_cast<const StringInitializer&>(init).value;
            for (char ch : str) {
                Value value{types_.charType(), -1, true, static_cast<int8_t>(ch)};
                Address addr = Address{AddressKind::Frame, elem, decl.frameOffset + baseOffset + static_cast<int>(index), {}, -1};
                storeToAddress(ctx, addr, elem, value);
                ++index;
            }
            Address addr = Address{AddressKind::Frame, elem, decl.frameOffset + baseOffset + static_cast<int>(index), {}, -1};
            storeToAddress(ctx, addr, elem, Value{types_.charType(), -1, true, 0});
            ++index;
        } else if (init.kind == InitializerKind::List) {
            auto& list = static_cast<ListInitializer&>(init);
            for (auto& item : list.items) {
                if (item->kind == InitializerKind::Expr) {
                    Value value = emitValue(ctx, *static_cast<ExprInitializer&>(*item).expr);
                    Address addr = Address{AddressKind::Frame, elem, decl.frameOffset + baseOffset + static_cast<int>(index * elem->size()), {}, -1};
                    storeToAddress(ctx, addr, elem, value);
                    release(ctx, value);
                }
                ++index;
            }
        } else {
            Value value = emitValue(ctx, *static_cast<ExprInitializer&>(init).expr);
            Address addr = Address{AddressKind::Frame, elem, decl.frameOffset + baseOffset, {}, -1};
            storeToAddress(ctx, addr, elem, value);
            release(ctx, value);
            index = 1;
        }
        while (index < decl.type->arrayLength) {
            Address addr = Address{AddressKind::Frame, elem, decl.frameOffset + baseOffset + static_cast<int>(index * elem->size()), {}, -1};
            storeToAddress(ctx, addr, elem, Value{elem, -1, true, 0});
            ++index;
        }
        return;
    }
    auto& exprInit = static_cast<ExprInitializer&>(init);
    Value value = emitValue(ctx, *exprInit.expr);
    Address addr = Address{AddressKind::Frame, decl.type, decl.frameOffset + baseOffset, {}, -1};
    storeToAddress(ctx, addr, decl.type, value);
    release(ctx, value);
}

void CodeGenerator::emitLocalDeclInit(FunctionContext& ctx, VarDecl& decl) {
    if (!decl.initializer) {
        return;
    }
    emitInitializerToVar(ctx, decl, *decl.initializer);
}

void CodeGenerator::emitStmt(FunctionContext& ctx, Stmt& stmt) {
    switch (stmt.kind) {
    case StmtKind::Block: {
        auto& block = static_cast<BlockStmt&>(stmt);
        for (auto& item : block.items) {
            emitStmt(ctx, *item);
        }
        break;
    }
    case StmtKind::Expr: {
        auto& exprStmt = static_cast<ExprStmt&>(stmt);
        if (exprStmt.expr) {
            Value value = emitValue(ctx, *exprStmt.expr);
            release(ctx, value);
        }
        break;
    }
    case StmtKind::Decl: {
        auto& declStmt = static_cast<DeclStmt&>(stmt);
        for (auto& decl : declStmt.decls) {
            emitLocalDeclInit(ctx, *decl);
        }
        break;
    }
    case StmtKind::If: {
        auto& ifStmt = static_cast<IfStmt&>(stmt);
        std::string thenLabel = newLabel(ctx, "if_then");
        std::string elseLabel = newLabel(ctx, "if_else");
        std::string endLabel = newLabel(ctx, "if_end");
        emitCondition(ctx, *ifStmt.condition, thenLabel, elseLabel);
        emitLabel(thenLabel);
        emitStmt(ctx, *ifStmt.thenStmt);
        emitBranch("br", endLabel);
        emitLabel(elseLabel);
        if (ifStmt.elseStmt) {
            emitStmt(ctx, *ifStmt.elseStmt);
        }
        emitLabel(endLabel);
        break;
    }
    case StmtKind::While: {
        auto& whileStmt = static_cast<WhileStmt&>(stmt);
        std::string condLabel = newLabel(ctx, "while_cond");
        std::string bodyLabel = newLabel(ctx, "while_body");
        std::string endLabel = newLabel(ctx, "while_end");
        ctx.loopLabels.push_back({endLabel, condLabel});
        emitLabel(condLabel);
        emitCondition(ctx, *whileStmt.condition, bodyLabel, endLabel);
        emitLabel(bodyLabel);
        emitStmt(ctx, *whileStmt.body);
        emitBranch("br", condLabel);
        emitLabel(endLabel);
        ctx.loopLabels.pop_back();
        break;
    }
    case StmtKind::For: {
        auto& forStmt = static_cast<ForStmt&>(stmt);
        std::string condLabel = newLabel(ctx, "for_cond");
        std::string bodyLabel = newLabel(ctx, "for_body");
        std::string stepLabel = newLabel(ctx, "for_step");
        std::string endLabel = newLabel(ctx, "for_end");
        if (forStmt.init) {
            emitStmt(ctx, *forStmt.init);
        }
        ctx.loopLabels.push_back({endLabel, stepLabel});
        emitLabel(condLabel);
        if (forStmt.condition) {
            emitCondition(ctx, *forStmt.condition, bodyLabel, endLabel);
        } else {
            emitBranch("br", bodyLabel);
        }
        emitLabel(bodyLabel);
        emitStmt(ctx, *forStmt.body);
        emitLabel(stepLabel);
        if (forStmt.step) {
            Value value = emitValue(ctx, *forStmt.step);
            release(ctx, value);
        }
        emitBranch("br", condLabel);
        emitLabel(endLabel);
        ctx.loopLabels.pop_back();
        break;
    }
    case StmtKind::Return: {
        auto& ret = static_cast<ReturnStmt&>(stmt);
        if (ret.value) {
            Value value = emitValue(ctx, *ret.value);
            value = materialize(ctx, value);
            emitMoveIfNeeded(value.reg, 0);
            if (value.reg != 0) {
                releaseReg(ctx, value.reg);
            } else {
                ctx.regUsed[0] = false;
            }
        }
        emitBranch("br", ctx.exitLabel);
        break;
    }
    case StmtKind::Break:
        emitBranch("br", ctx.loopLabels.back().first);
        break;
    case StmtKind::Continue:
        emitBranch("br", ctx.loopLabels.back().second);
        break;
    }
}

void CodeGenerator::emitFunction(FunctionDecl& function) {
    layoutFunction(function);

    FunctionContext ctx;
    ctx.function = &function;
    ctx.exitLabel = "__c2cdm_" + function.name + "_exit";
    emitLabel(function.asmName);
    emitLine("    push r7");
    emitLine("    ldsp r7");
    if (function.frameSize > 0) {
        emitLine("    addsp -" + std::to_string(function.frameSize));
    }
    if (function.type->returnType->kind == TypeKind::Int || function.type->returnType->kind == TypeKind::Char ||
        function.type->returnType->kind == TypeKind::Pointer) {
        emitLine("    sub r0, r0");
    }
    emitStmt(ctx, *function.body);
    emitLabel(ctx.exitLabel);
    if (function.frameSize > 0) {
        emitLine("    addsp " + std::to_string(function.frameSize));
    }
    emitLine("    pop r7");
    emitLine("    rts");
    emitLine("");
}

void CodeGenerator::emitHelpers() {
    if (needMulHelper_) {
        emitMulHelper();
    }
    if (needDivHelper_) {
        emitDivHelper();
    }
    if (needModHelper_) {
        emitModHelper();
    }
    if (needShlHelper_) {
        emitShiftHelper("__c2cdm_shl16", "shl");
    }
    if (needShrHelper_) {
        emitShiftHelper("__c2cdm_shr16", "shr");
    }
    if (needShraHelper_) {
        emitShiftHelper("__c2cdm_shra16", "shra");
    }
    if (usesIoCoreHelpers()) {
        emitIoCoreHelpers();
    }
    for (const std::string& name : usedBuiltinNames_) {
        emitBuiltinHelper(name);
    }
}

void CodeGenerator::emitMulHelper() {
    emitLabel("__mul16");
    emitLine("    push r7");
    emitLine("    ldsp r7");
    emitLine("    lsw r0, 4");
    emitLine("    lsw r1, 6");
    emitLine("    sub r2, r2");
    emitLine("    sub r3, r3");
    emitLine("    ldi r6, 1");
    emitLine("    move r0, r0");
    emitLine("    bpl __mul16_abs_a_done");
    emitLine("    neg r0, r0");
    emitLine("    xor r3, r6, r3");
    emitLabel("__mul16_abs_a_done");
    emitLine("    move r1, r1");
    emitLine("    bpl __mul16_abs_b_done");
    emitLine("    neg r1, r1");
    emitLine("    xor r3, r6, r3");
    emitLabel("__mul16_abs_b_done");
    emitLine("    cmp r0, r1");
    emitLine("    bhs __mul16_order_ok");
    emitLine("    move r0, r4");
    emitLine("    move r1, r0");
    emitLine("    move r4, r1");
    emitLabel("__mul16_order_ok");
    emitLabel("__mul16_loop");
    emitLine("    move r1, r1");
    emitLine("    bz __mul16_finish");
    emitLine("    bit r1, r6");
    emitLine("    bz __mul16_skip_add");
    emitLine("    add r2, r0, r2");
    emitLabel("__mul16_skip_add");
    emitLine("    shl r0, r0, 1");
    emitLine("    shr r1, r1, 1");
    emitLine("    br __mul16_loop");
    emitLabel("__mul16_finish");
    emitLine("    move r3, r3");
    emitLine("    bz __mul16_done");
    emitLine("    neg r2, r2");
    emitLabel("__mul16_done");
    emitLine("    move r2, r0");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLine("");
}

void CodeGenerator::emitDivHelper() {
    emitLabel("__div16");
    emitLine("    push r7");
    emitLine("    ldsp r7");
    emitLine("    lsw r0, 4");
    emitLine("    lsw r1, 6");
    emitLine("    sub r2, r2");
    emitLine("    sub r3, r3");
    emitLine("    sub r5, r5");
    emitLine("    ldi r6, 1");
    emitLine("    move r1, r1");
    emitLine("    bz __div16_zero");
    emitLine("    move r0, r0");
    emitLine("    bpl __div16_abs_a_done");
    emitLine("    neg r0, r0");
    emitLine("    xor r5, r6, r5");
    emitLabel("__div16_abs_a_done");
    emitLine("    move r1, r1");
    emitLine("    bpl __div16_abs_b_done");
    emitLine("    neg r1, r1");
    emitLine("    xor r5, r6, r5");
    emitLabel("__div16_abs_b_done");
    emitLine("    cmp r1, 1");
    emitLine("    bne __div16_not_one");
    emitLine("    move r0, r2");
    emitLine("    br __div16_quotient_ready");
    emitLabel("__div16_not_one");
    emitLine("    cmp r0, r1");
    emitLine("    blo __div16_less");
    emitLine("    ldi r4, 16");
    emitLabel("__div16_loop");
    emitLine("    shl r2, r2, 1");
    emitLine("    shl r0, r0, 1");
    emitLine("    rcl r3, r3, 1");
    emitLine("    cmp r3, r1");
    emitLine("    blo __div16_skip_sub");
    emitLine("    sub r3, r1, r3");
    emitLine("    or r2, r6, r2");
    emitLabel("__div16_skip_sub");
    emitLine("    sub r4, 1");
    emitLine("    bnz __div16_loop");
    emitLabel("__div16_quotient_ready");
    emitLine("    move r5, r5");
    emitLine("    bz __div16_done");
    emitLine("    neg r2, r2");
    emitLabel("__div16_done");
    emitLine("    move r2, r0");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLabel("__div16_less");
    emitLine("    sub r2, r2");
    emitLine("    br __div16_quotient_ready");
    emitLabel("__div16_zero");
    emitLine("    sub r0, r0");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLine("");
}

void CodeGenerator::emitModHelper() {
    emitLabel("__mod16");
    emitLine("    push r7");
    emitLine("    ldsp r7");
    emitLine("    lsw r0, 4");
    emitLine("    lsw r1, 6");
    emitLine("    sub r2, r2");
    emitLine("    sub r3, r3");
    emitLine("    sub r5, r5");
    emitLine("    ldi r6, 1");
    emitLine("    move r1, r1");
    emitLine("    bz __mod16_zero");
    emitLine("    move r0, r0");
    emitLine("    bpl __mod16_abs_a_done");
    emitLine("    neg r0, r0");
    emitLine("    xor r5, r6, r5");
    emitLabel("__mod16_abs_a_done");
    emitLine("    move r1, r1");
    emitLine("    bpl __mod16_abs_b_done");
    emitLine("    neg r1, r1");
    emitLabel("__mod16_abs_b_done");
    emitLine("    cmp r1, 1");
    emitLine("    beq __mod16_zero");
    emitLine("    cmp r0, r1");
    emitLine("    blo __mod16_less");
    emitLine("    ldi r4, 16");
    emitLabel("__mod16_loop");
    emitLine("    shl r2, r2, 1");
    emitLine("    shl r0, r0, 1");
    emitLine("    rcl r3, r3, 1");
    emitLine("    cmp r3, r1");
    emitLine("    blo __mod16_skip_sub");
    emitLine("    sub r3, r1, r3");
    emitLine("    or r2, r6, r2");
    emitLabel("__mod16_skip_sub");
    emitLine("    sub r4, 1");
    emitLine("    bnz __mod16_loop");
    emitLine("    move r5, r5");
    emitLine("    bz __mod16_done");
    emitLine("    neg r3, r3");
    emitLabel("__mod16_done");
    emitLine("    move r3, r0");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLabel("__mod16_less");
    emitLine("    move r0, r3");
    emitLine("    br __mod16_done");
    emitLabel("__mod16_zero");
    emitLine("    sub r0, r0");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLine("");
}

void CodeGenerator::emitShiftHelper(const std::string& name, const std::string& mnemonic) {
    emitLabel(name);
    emitLine("    push r7");
    emitLine("    ldsp r7");
    emitLine("    lsw r0, 4");
    emitLine("    lsw r1, 6");
    emitLabel(name + "_loop");
    emitLine("    move r1, r1");
    emitLine("    bz " + name + "_done");
    emitLine("    " + mnemonic + " r0, r0, 1");
    emitLine("    sub r1, 1");
    emitLine("    br " + name + "_loop");
    emitLabel(name + "_done");
    emitLine("    pop r7");
    emitLine("    rts");
    emitLine("");
}

bool CodeGenerator::usesIoCoreHelpers() const {
    // Общий IO runtime нужен только если программа реально вызвала одну из IO-функций
    static const std::set<std::string> ioNames = {
        "cdm_putchar", "cdm_getchar", "puts", "gets", "printf1", "printf2", "scanf1", "scanf2",
    };
    for (const std::string& name : usedBuiltinNames_) {
        if (ioNames.count(name)) {
            return true;
        }
    }
    return false;
}

void CodeGenerator::emitIoCoreHelpers() {
    // Общий runtime для консольного ввода-вывода поверх MMIO-регистров
    auto hex = [](int value) {
        std::ostringstream out;
        out << "0x" << std::hex << std::nouppercase << value;
        return out.str();
    };
    auto emitDecimalDigitBlock = [&](int divisor, bool alwaysPrint) {
        // Печать decimal digit делается повторным вычитанием, чтобы не тянуть div helper
        emitLine("    ldi r1, " + std::to_string(divisor));
        emitLine("    sub r2, r2");
        emitLabel("__c2cdm_io_print_int_div_" + std::to_string(divisor));
        emitLine("    cmp r6, r1");
        emitLine("    blo __c2cdm_io_print_int_after_" + std::to_string(divisor));
        emitLine("    sub r6, r1, r6");
        emitLine("    add r2, 1");
        emitLine("    br __c2cdm_io_print_int_div_" + std::to_string(divisor));
        emitLabel("__c2cdm_io_print_int_after_" + std::to_string(divisor));
        if (!alwaysPrint) {
            emitLine("    move r5, r5");
            emitLine("    bnz __c2cdm_io_print_int_emit_" + std::to_string(divisor));
            emitLine("    move r2, r2");
            emitLine("    bz __c2cdm_io_print_int_skip_" + std::to_string(divisor));
        }
        emitLabel("__c2cdm_io_print_int_emit_" + std::to_string(divisor));
        emitLine("    ldi r5, 1");
        emitLine("    move r2, r0");
        emitLine("    add r0, 48");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r4, 1");
        if (!alwaysPrint) {
            emitLabel("__c2cdm_io_print_int_skip_" + std::to_string(divisor));
        }
    };

    emitLabel("__c2cdm_io_putchar");
    // Символ отправляется как data byte плюс фронт strobe 0 -> 1
    emitLine("    ldi r1, " + hex(ioConfig_.printfData));
    emitLine("    ldi r2, " + hex(ioConfig_.printfStrobe));
    emitLine("    sub r3, r3");
    emitLine("    stb r2, r3");
    emitLine("    stb r1, r0");
    emitLine("    ldi r3, 1");
    emitLine("    stb r2, r3");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_getchar_raw");
    // Чтение клавиатуры запрашивает новый символ через strobe и забирает data byte
    emitLine("    ldi r1, " + hex(ioConfig_.scanfStrobe));
    emitLine("    sub r2, r2");
    emitLine("    stb r1, r2");
    emitLine("    ldi r2, 1");
    emitLine("    stb r1, r2");
    emitLine("    ldi r1, " + hex(ioConfig_.scanfData));
    emitLine("    ldb r1, r0");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_getchar_echo");
    // Нулевой байт означает "символа нет", поэтому его не echo-печатаем
    emitLine("    jsr __c2cdm_io_getchar_raw");
    emitLine("    move r0, r0");
    emitLine("    bz __c2cdm_io_getchar_echo_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLabel("__c2cdm_io_getchar_echo_done");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_puts_raw");
    // Raw puts не добавляет '\n'; это нужно для printf("%s", ...)
    emitLine("    move r0, r4");
    emitLine("    sub r5, r5");
    emitLabel("__c2cdm_io_puts_raw_loop");
    emitLine("    ldb r4, r0");
    emitLine("    move r0, r0");
    emitLine("    bz __c2cdm_io_puts_raw_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    add r4, 1");
    emitLine("    add r5, 1");
    emitLine("    br __c2cdm_io_puts_raw_loop");
    emitLabel("__c2cdm_io_puts_raw_done");
    emitLine("    move r5, r0");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_gets_raw");
    // gets хранит строку до Enter и поддерживает backspace на уровне буфера
    emitLine("    move r0, r4");
    emitLine("    move r0, r6");
    emitLabel("__c2cdm_io_gets_raw_loop");
    emitLine("    jsr __c2cdm_io_getchar_raw");
    emitLine("    move r0, r0");
    emitLine("    bz __c2cdm_io_gets_raw_loop");
    emitLine("    cmp r0, 8");
    emitLine("    beq __c2cdm_io_gets_raw_backspace");
    emitLine("    ldi r1, 127");
    emitLine("    cmp r0, r1");
    emitLine("    beq __c2cdm_io_gets_raw_backspace");
    emitLine("    cmp r0, 13");
    emitLine("    beq __c2cdm_io_gets_raw_cr_done");
    emitLine("    cmp r0, 10");
    emitLine("    beq __c2cdm_io_gets_raw_echo_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    stb r4, r0");
    emitLine("    add r4, 1");
    emitLine("    br __c2cdm_io_gets_raw_loop");
    emitLabel("__c2cdm_io_gets_raw_backspace");
    // Backspace не должен уходить левее начала буфера
    emitLine("    cmp r4, r6");
    emitLine("    beq __c2cdm_io_gets_raw_loop");
    emitLine("    ldi r0, 8");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    sub r4, 1");
    emitLine("    sub r0, r0");
    emitLine("    stb r4, r0");
    emitLine("    br __c2cdm_io_gets_raw_loop");
    emitLabel("__c2cdm_io_gets_raw_cr_done");
    emitLine("    ldi r0, 10");
    emitLabel("__c2cdm_io_gets_raw_echo_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLabel("__c2cdm_io_gets_raw_done");
    emitLine("    sub r0, r0");
    emitLine("    stb r4, r0");
    emitLine("    move r6, r0");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_read_char");
    // scanf("%c") берет первый ненулевой символ до Enter
    emitLine("    move r0, r4");
    emitLine("    sub r5, r5");
    emitLabel("__c2cdm_io_read_char_loop");
    emitLine("    jsr __c2cdm_io_getchar_raw");
    emitLine("    move r0, r0");
    emitLine("    bz __c2cdm_io_read_char_loop");
    emitLine("    cmp r0, 8");
    emitLine("    beq __c2cdm_io_read_char_backspace");
    emitLine("    ldi r1, 127");
    emitLine("    cmp r0, r1");
    emitLine("    beq __c2cdm_io_read_char_backspace");
    emitLine("    cmp r0, 13");
    emitLine("    beq __c2cdm_io_read_char_cr_done");
    emitLine("    cmp r0, 10");
    emitLine("    beq __c2cdm_io_read_char_echo_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    move r5, r5");
    emitLine("    bnz __c2cdm_io_read_char_loop");
    emitLine("    stb r4, r0");
    emitLine("    ldi r5, 1");
    emitLine("    br __c2cdm_io_read_char_loop");
    emitLabel("__c2cdm_io_read_char_backspace");
    emitLine("    move r5, r5");
    emitLine("    bz __c2cdm_io_read_char_loop");
    emitLine("    ldi r0, 8");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    sub r0, r0");
    emitLine("    stb r4, r0");
    emitLine("    sub r5, r5");
    emitLine("    br __c2cdm_io_read_char_loop");
    emitLabel("__c2cdm_io_read_char_cr_done");
    emitLine("    ldi r0, 10");
    emitLabel("__c2cdm_io_read_char_echo_done");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLabel("__c2cdm_io_read_char_done");
    emitLine("    move r5, r0");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_read_int");
    // Число читается через строковый буфер, чтобы backspace работал так же, как в gets
    emitLine("    push r0");
    emitLine("    ldi r0, __c2cdm_io_scan_buffer");
    emitLine("    jsr __c2cdm_io_gets_raw");
    emitLine("    pop r6");
    emitLine("    ldi r4, __c2cdm_io_scan_buffer");
    emitLine("    sub r5, r5");
    emitLine("    sub r3, r3");
    emitLine("    ldb r4, r0");
    emitLine("    cmp r0, 45");
    emitLine("    bne __c2cdm_io_read_int_loop");
    emitLine("    ldi r3, 1");
    emitLine("    add r4, 1");
    emitLabel("__c2cdm_io_read_int_loop");
    emitLine("    ldb r4, r0");
    emitLine("    move r0, r0");
    emitLine("    beq __c2cdm_io_read_int_done");
    emitLine("    cmp r0, 48");
    emitLine("    blo __c2cdm_io_read_int_next");
    emitLine("    cmp r0, 58");
    emitLine("    bhs __c2cdm_io_read_int_next");
    emitLine("    sub r0, 48");
    emitLine("    move r5, r1");
    emitLine("    shl r5, r5, 3");
    emitLine("    shl r1, r1, 1");
    emitLine("    add r5, r1, r5");
    emitLine("    add r5, r0, r5");
    emitLabel("__c2cdm_io_read_int_next");
    emitLine("    add r4, 1");
    emitLine("    br __c2cdm_io_read_int_loop");
    emitLabel("__c2cdm_io_read_int_done");
    emitLine("    move r3, r3");
    emitLine("    bz __c2cdm_io_read_int_store");
    emitLine("    neg r5, r5");
    emitLabel("__c2cdm_io_read_int_store");
    emitLine("    stw r6, r5");
    emitLine("    ldi r0, 1");
    emitLine("    rts");
    emitLine("");

    emitLabel("__c2cdm_io_print_int");
    // Печать int работает со знаком и затем выводит десятичные разряды слева направо
    emitLine("    sub r4, r4");
    emitLine("    sub r5, r5");
    emitLine("    move r0, r6");
    emitLine("    move r6, r6");
    emitLine("    bpl __c2cdm_io_print_int_abs");
    emitLine("    ldi r0, 45");
    emitLine("    jsr __c2cdm_io_putchar");
    emitLine("    add r4, 1");
    emitLine("    neg r6, r6");
    emitLabel("__c2cdm_io_print_int_abs");
    emitDecimalDigitBlock(10000, false);
    emitDecimalDigitBlock(1000, false);
    emitDecimalDigitBlock(100, false);
    emitDecimalDigitBlock(10, false);
    emitDecimalDigitBlock(1, true);
    emitLine("    move r4, r0");
    emitLine("    rts");
    emitLine("");

    emitLine("align 2");
    emitLabel("__c2cdm_io_scan_buffer");
    // Небольшой общий буфер нужен только runtime scanf("%d")
    emitLine("    ds 32");
    emitLine("");
}

void CodeGenerator::emitBuiltinHelper(const std::string& name) {
    if (name == "cdm_putchar") {
        // Публичная builtin-обертка соблюдает обычный function ABI
        emitLabel("__c2cdm_builtin_cdm_putchar");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r0, 4");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    ldi r0, 1");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "cdm_getchar") {
        emitLabel("__c2cdm_builtin_cdm_getchar");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    jsr __c2cdm_io_getchar_echo");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "puts") {
        // puts = raw string print + '\n'
        emitLabel("__c2cdm_builtin_puts");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r0, 4");
        emitLine("    jsr __c2cdm_io_puts_raw");
        emitLine("    move r0, r4");
        emitLine("    ldi r0, 10");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r4, 1");
        emitLine("    move r4, r0");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "gets") {
        emitLabel("__c2cdm_builtin_gets");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r0, 4");
        emitLine("    jsr __c2cdm_io_gets_raw");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "printf1") {
        // printf с одним аргументом эквивалентен печати строки без добавления '\n'
        emitLabel("__c2cdm_builtin_printf1");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r0, 4");
        emitLine("    jsr __c2cdm_io_puts_raw");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "printf2") {
        // Форматированный ввод-вывод поддерживает одну подстановку: %d, %c или %s
        emitLabel("__c2cdm_builtin_printf2");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r4, 4");
        emitLine("    lsw r6, 6");
        emitLine("    sub r5, r5");
        emitLabel("__c2cdm_builtin_printf2_loop");
        emitLine("    ldb r4, r0");
        emitLine("    move r0, r0");
        emitLine("    bz __c2cdm_builtin_printf2_done");
        emitLine("    cmp r0, 37");
        emitLine("    beq __c2cdm_builtin_printf2_format");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r4, 1");
        emitLine("    add r5, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_format");
        emitLine("    add r4, 1");
        emitLine("    ldb r4, r0");
        emitLine("    move r0, r0");
        emitLine("    bz __c2cdm_builtin_printf2_done");
        emitLine("    cmp r0, 37");
        emitLine("    beq __c2cdm_builtin_printf2_percent");
        emitLine("    ldi r1, 100");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_printf2_int");
        emitLine("    ldi r1, 99");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_printf2_char");
        emitLine("    ldi r1, 115");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_printf2_string");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r5, 1");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_percent");
        emitLine("    ldi r0, 37");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r5, 1");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_char");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_putchar");
        emitLine("    add r5, 1");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_int");
        emitLine("    push r4");
        emitLine("    push r5");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_print_int");
        emitLine("    move r0, r3");
        emitLine("    pop r5");
        emitLine("    pop r4");
        emitLine("    add r5, r3, r5");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_string");
        emitLine("    push r4");
        emitLine("    push r5");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_puts_raw");
        emitLine("    move r0, r3");
        emitLine("    pop r5");
        emitLine("    pop r4");
        emitLine("    add r5, r3, r5");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_printf2_loop");
        emitLabel("__c2cdm_builtin_printf2_done");
        emitLine("    move r5, r0");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "scanf1") {
        // Старый однопараметрический scanf оставлен как чтение строки в буфер
        emitLabel("__c2cdm_builtin_scanf1");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r0, 4");
        emitLine("    jsr __c2cdm_io_gets_raw");
        emitLine("    ldi r0, 1");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
    if (name == "scanf2") {
        // scanf ищет первый форматный спецификатор и читает ровно одно значение
        emitLabel("__c2cdm_builtin_scanf2");
        emitLine("    push r7");
        emitLine("    ldsp r7");
        emitLine("    lsw r4, 4");
        emitLine("    lsw r6, 6");
        emitLabel("__c2cdm_builtin_scanf2_find");
        emitLine("    ldb r4, r0");
        emitLine("    move r0, r0");
        emitLine("    bz __c2cdm_builtin_scanf2_none");
        emitLine("    cmp r0, 37");
        emitLine("    beq __c2cdm_builtin_scanf2_spec");
        emitLine("    add r4, 1");
        emitLine("    br __c2cdm_builtin_scanf2_find");
        emitLabel("__c2cdm_builtin_scanf2_spec");
        emitLine("    add r4, 1");
        emitLine("    ldb r4, r0");
        emitLine("    ldi r1, 100");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_scanf2_int");
        emitLine("    ldi r1, 99");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_scanf2_char");
        emitLine("    ldi r1, 115");
        emitLine("    cmp r0, r1");
        emitLine("    beq __c2cdm_builtin_scanf2_string");
        emitLabel("__c2cdm_builtin_scanf2_none");
        emitLine("    sub r0, r0");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLabel("__c2cdm_builtin_scanf2_int");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_read_int");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLabel("__c2cdm_builtin_scanf2_char");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_read_char");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLabel("__c2cdm_builtin_scanf2_string");
        emitLine("    move r6, r0");
        emitLine("    jsr __c2cdm_io_gets_raw");
        emitLine("    ldi r0, 1");
        emitLine("    pop r7");
        emitLine("    rts");
        emitLine("");
        return;
    }
}

}  // namespace c2cdm
