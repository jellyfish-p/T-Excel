#include "formula_internal.h"
#include <ctype.h>
#include <math.h>

static Value numeric(Value value)
{
    if (value.kind == VALUE_ERROR || value.kind == VALUE_NUMBER) return value;
    if (value.kind == VALUE_EMPTY) return value_number(0);
    return value_error(ERROR_VALUE);
}

static Value evaluate(const Formula *f, const Node *n, FormulaResolver resolve, void *context);

static Value binary(TokenKind op, Value left, Value right)
{
    if (left.kind == VALUE_ERROR) return left;
    if (right.kind == VALUE_ERROR) return right;
    if (op >= TK_EQ && op <= TK_GE) {
        int cmp;
        if (left.kind == VALUE_TEXT && right.kind == VALUE_TEXT) {
            const unsigned char *a = (const unsigned char *)left.text;
            const unsigned char *b = (const unsigned char *)right.text;
            while (*a && *b && tolower(*a) == tolower(*b)) { ++a; ++b; }
            cmp = tolower(*a) - tolower(*b);
        } else {
            left = numeric(left); right = numeric(right);
            if (left.kind == VALUE_ERROR) return left;
            if (right.kind == VALUE_ERROR) return right;
            cmp = (left.number > right.number) - (left.number < right.number);
        }
        bool result = op == TK_EQ ? cmp == 0 : op == TK_NE ? cmp != 0 :
                      op == TK_LT ? cmp < 0 : op == TK_LE ? cmp <= 0 :
                      op == TK_GT ? cmp > 0 : cmp >= 0;
        return value_number(result ? 1 : 0);
    }
    left = numeric(left); right = numeric(right);
    if (left.kind == VALUE_ERROR) return left;
    if (right.kind == VALUE_ERROR) return right;
    double a = left.number, b = right.number;
    switch (op) {
    case TK_PLUS: return value_number(a + b);
    case TK_MINUS: return value_number(a - b);
    case TK_STAR: return value_number(a * b);
    case TK_SLASH: return b == 0 ? value_error(ERROR_DIV_ZERO) : value_number(a / b);
    case TK_POWER: return value_number(pow(a, b));
    default: return value_error(ERROR_VALUE);
    }
}

typedef struct { double sum, min, max; size_t count; bool all, any; ErrorCode error; } Aggregate;

static void aggregate_value(Aggregate *a, Value v, Function function)
{
    if (v.kind == VALUE_ERROR) {
        if (function != FN_COUNT && a->error == ERROR_NONE) a->error = v.error;
        return;
    }
    if (v.kind != VALUE_NUMBER) return;
    if (!a->count || v.number < a->min) a->min = v.number;
    if (!a->count || v.number > a->max) a->max = v.number;
    a->sum += v.number;
    a->all = a->all && v.number != 0;
    a->any = a->any || v.number != 0;
    ++a->count;
}

static Value call(const Formula *f, const Node *n, FormulaResolver resolve, void *context)
{
    Function fn = n->as.call.function;
    Node **args = n->as.call.args;
    size_t count = n->as.call.count;
    /* IF deliberately resolves only its chosen branch. Its static dependency
     * edges still include both branches so later changes invalidate correctly. */
    if (fn == FN_IF) {
        Value condition = numeric(evaluate(f, args[0], resolve, context));
        if (condition.kind == VALUE_ERROR) return condition;
        if (condition.number != 0) return evaluate(f, args[1], resolve, context);
        return count == 3 ? evaluate(f, args[2], resolve, context) : value_number(0);
    }
    if (fn == FN_ABS || fn == FN_ROUND || fn == FN_NOT) {
        Value v = numeric(evaluate(f, args[0], resolve, context));
        if (v.kind == VALUE_ERROR) return v;
        if (fn == FN_ABS) return value_number(fabs(v.number));
        if (fn == FN_NOT) return value_number(v.number == 0 ? 1 : 0);
        Value digits = count == 2 ? numeric(evaluate(f, args[1], resolve, context)) : value_number(0);
        if (digits.kind == VALUE_ERROR) return digits;
        if (digits.number > 308 || digits.number < -308) return value_error(ERROR_NUM);
        double factor = pow(10, trunc(digits.number));
        if (!isfinite(v.number * factor)) return value_error(ERROR_NUM);
        return value_number(round(v.number * factor) / factor);
    }
    Aggregate a = { .all = true };
    for (size_t i = 0; i < count; ++i) {
        const Node *arg = args[i];
        if (arg->kind == NODE_RANGE) {
            for (size_t row = arg->as.range.first.row; row <= arg->as.range.last.row; ++row)
                for (size_t col = arg->as.range.first.col; col <= arg->as.range.last.col; ++col)
                    aggregate_value(&a, resolve(context, row * f->cols + col), fn);
        } else aggregate_value(&a, evaluate(f, arg, resolve, context), fn);
    }
    if (a.error) return value_error(a.error);
    switch (fn) {
    case FN_SUM: return value_number(a.sum);
    case FN_AVERAGE: return a.count ? value_number(a.sum / (double)a.count) : value_error(ERROR_DIV_ZERO);
    case FN_MIN: return value_number(a.count ? a.min : 0);
    case FN_MAX: return value_number(a.count ? a.max : 0);
    case FN_COUNT: return value_number((double)a.count);
    case FN_AND: return a.count ? value_number(a.all ? 1 : 0) : value_error(ERROR_VALUE);
    case FN_OR: return a.count ? value_number(a.any ? 1 : 0) : value_error(ERROR_VALUE);
    default: return value_error(ERROR_NAME);
    }
}

static Value evaluate(const Formula *f, const Node *n, FormulaResolver resolve, void *context)
{
    switch (n->kind) {
    case NODE_NUMBER: return value_number(n->as.number);
    case NODE_TEXT: return value_text(n->as.text);
    case NODE_REFERENCE: return resolve(context, n->as.reference);
    case NODE_RANGE: return value_error(ERROR_VALUE);
    case NODE_CALL: return call(f, n, resolve, context);
    case NODE_BINARY: {
        Value left = evaluate(f, n->as.operation.left, resolve, context);
        if (left.kind == VALUE_ERROR) return left;
        return binary(n->as.operation.op, left, evaluate(f, n->as.operation.right, resolve, context));
    }
    case NODE_UNARY: {
        Value v = numeric(evaluate(f, n->as.operation.left, resolve, context));
        if (v.kind == VALUE_ERROR) return v;
        return value_number(n->as.operation.op == TK_MINUS ? -v.number :
                            n->as.operation.op == TK_PERCENT ? v.number / 100 : v.number);
    }
    }
    return value_error(ERROR_VALUE);
}

Value formula_evaluate(const Formula *f, FormulaResolver resolve, void *context)
{
    if (!f || !resolve) return value_error(ERROR_VALUE);
    return evaluate(f, f->root, resolve, context);
}
