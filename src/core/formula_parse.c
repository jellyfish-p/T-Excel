#include "formula_internal.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The parser has explicit budgets: hostile input cannot grow an unbounded tree,
 * recurse indefinitely, or expand an arbitrarily large set of range edges. */
#define MAX_NODES 4096u
#define MAX_DEPTH 128u
#define MAX_REFERENCES 100000u
#define MAX_EXPRESSION 4096u

typedef struct { TokenKind kind; const char *start; size_t length; double number; } Token;
typedef struct {
    const char *source, *cursor;
    Token token;
    Formula *formula;
    unsigned char *seen;
    size_t references;
    unsigned nesting;
    ErrorCode error;
    char *detail;
    size_t detail_capacity;
} Parser;

static void fail(Parser *p, ErrorCode code, const char *message)
{
    if (p->error != ERROR_NONE) return;
    p->error = code;
    if (p->detail && p->detail_capacity)
        snprintf(p->detail, p->detail_capacity, "Byte %zu: %s",
                 (size_t)(p->token.start - p->source) + 1, message);
}

static void advance(Parser *p)
{
    const char *s = p->cursor;
    while (isspace((unsigned char)*s)) ++s;
    p->token = (Token){ .kind = TK_INVALID, .start = s, .length = 1 };
    if (!*s) { p->token.kind = TK_END; p->token.length = 0; p->cursor = s; return; }
    if (isdigit((unsigned char)*s) || (*s == '.' && isdigit((unsigned char)s[1]))) {
        char *end;
        p->token.number = strtod(s, &end);
        p->token.kind = TK_NUMBER;
        p->token.length = (size_t)(end - s);
        p->cursor = end;
        return;
    }
    if (isalpha((unsigned char)*s) || *s == '$' || *s == '_') {
        const char *end = s + 1;
        while (isalnum((unsigned char)*end) || *end == '$' || *end == '_') ++end;
        p->token.kind = TK_WORD;
        p->token.length = (size_t)(end - s);
        p->cursor = end;
        return;
    }
    if (*s == '"') {
        const char *end = s + 1;
        while (*end) {
            if (*end == '"') {
                if (end[1] == '"') { end += 2; continue; }
                ++end;
                p->token.kind = TK_STRING;
                break;
            }
            ++end;
        }
        p->token.length = (size_t)(end - s);
        p->cursor = end;
        return;
    }
    switch (*s) {
    case '+': p->token.kind = TK_PLUS; break;
    case '-': p->token.kind = TK_MINUS; break;
    case '*': p->token.kind = TK_STAR; break;
    case '/': p->token.kind = TK_SLASH; break;
    case '^': p->token.kind = TK_POWER; break;
    case '%': p->token.kind = TK_PERCENT; break;
    case '(': p->token.kind = TK_LPAREN; break;
    case ')': p->token.kind = TK_RPAREN; break;
    case ',': p->token.kind = TK_COMMA; break;
    case ':': p->token.kind = TK_COLON; break;
    case '=': p->token.kind = TK_EQ; break;
    case '<':
        p->token.kind = s[1] == '=' ? TK_LE : s[1] == '>' ? TK_NE : TK_LT;
        if (s[1] == '=' || s[1] == '>') p->token.length = 2;
        break;
    case '>':
        p->token.kind = s[1] == '=' ? TK_GE : TK_GT;
        if (s[1] == '=') p->token.length = 2;
        break;
    default: break;
    }
    p->cursor = s + p->token.length;
}

static bool word_is(Token token, const char *word)
{
    if (strlen(word) != token.length) return false;
    for (size_t i = 0; i < token.length; ++i)
        if (toupper((unsigned char)token.start[i]) != word[i]) return false;
    return true;
}

static Node *new_node(Parser *p, NodeKind kind)
{
    if (p->error) return NULL;
    if (p->formula->node_count >= MAX_NODES) {
        fail(p, ERROR_LIMIT, "Formula has too many operations"); return NULL;
    }
    Node *n = calloc(1, sizeof(*n));
    if (!n) { fail(p, ERROR_MEMORY, "Out of memory"); return NULL; }
    n->kind = kind;
    n->depth = 1;
    n->allocation_next = p->formula->allocations;
    p->formula->allocations = n;
    ++p->formula->node_count;
    return n;
}

/* Edges are deduplicated at parse time, so A1+A1 schedules its consumer once. */
static bool add_dependency(Parser *p, CellAddress address)
{
    if (++p->references > MAX_REFERENCES) {
        fail(p, ERROR_LIMIT, "Too many expanded references"); return false;
    }
    size_t id = address.row * p->formula->cols + address.col;
    if (p->seen[id]) return true;
    Formula *f = p->formula;
    if (f->dependency_count == f->dependency_capacity) {
        size_t capacity = f->dependency_capacity ? f->dependency_capacity * 2 : 8;
        size_t *items = realloc(f->dependencies, capacity * sizeof(*items));
        if (!items) { fail(p, ERROR_MEMORY, "Out of memory"); return false; }
        f->dependencies = items;
        f->dependency_capacity = capacity;
    }
    f->dependencies[f->dependency_count++] = id;
    p->seen[id] = 1;
    return true;
}

static bool token_address(Parser *p, Token token, CellAddress *out)
{
    size_t consumed = address_parse_prefix(token.start, out);
    if (!consumed || consumed != token.length) return false;
    if (out->row >= p->formula->rows || out->col >= p->formula->cols) {
        fail(p, ERROR_REF, "Reference is outside the sheet"); return false;
    }
    return true;
}

static Node *expression(Parser *p, int minimum_precedence);

static Node *operation(Parser *p, TokenKind op, Node *left, Node *right)
{
    if (!left || (p->error != ERROR_NONE)) return NULL;
    unsigned depth = left->depth;
    if (right && right->depth > depth) depth = right->depth;
    if (depth >= MAX_DEPTH) { fail(p, ERROR_LIMIT, "Formula nesting is too deep"); return NULL; }
    Node *n = new_node(p, right ? NODE_BINARY : NODE_UNARY);
    if (n) {
        n->depth = depth + 1;
        n->as.operation.op = op;
        n->as.operation.left = left;
        n->as.operation.right = right;
    }
    return n;
}

static Node *parse_call(Parser *p, Token name)
{
    static const char *const names[] = { "SUM", "AVERAGE", "MIN", "MAX", "COUNT",
                                        "IF", "ABS", "ROUND", "AND", "OR", "NOT" };
    size_t fn;
    for (fn = 0; fn < sizeof(names) / sizeof(names[0]); ++fn)
        if (word_is(name, names[fn])) break;
    if (fn == sizeof(names) / sizeof(names[0])) {
        fail(p, ERROR_NAME, "Unknown function"); return NULL;
    }
    Node *n = new_node(p, NODE_CALL);
    if (!n) return NULL;
    n->as.call.function = (Function)fn;
    advance(p); /* '(' */
    if (p->token.kind != TK_RPAREN) {
        for (;;) {
            Node *arg = expression(p, 0);
            if (!arg) return NULL;
            size_t count = n->as.call.count;
            Node **args = realloc(n->as.call.args, (count + 1) * sizeof(*args));
            if (!args) { fail(p, ERROR_MEMORY, "Out of memory"); return NULL; }
            n->as.call.args = args;
            n->as.call.args[count] = arg;
            n->as.call.count = count + 1;
            if (arg->depth + 1 > n->depth) n->depth = arg->depth + 1;
            if (n->depth > MAX_DEPTH) { fail(p, ERROR_LIMIT, "Formula nesting is too deep"); return NULL; }
            if (p->token.kind != TK_COMMA) break;
            advance(p);
        }
    }
    if (p->token.kind != TK_RPAREN) { fail(p, ERROR_PARSE, "Expected ')'"); return NULL; }
    advance(p);
    size_t count = n->as.call.count;
    bool valid = true;
    if (fn == FN_IF) valid = count == 2 || count == 3;
    else if (fn == FN_ABS || fn == FN_NOT) valid = count == 1;
    else if (fn == FN_ROUND) valid = count == 1 || count == 2;
    else if (fn == FN_AND || fn == FN_OR) valid = count > 0;
    if (!valid) { fail(p, ERROR_VALUE, "Wrong number of function arguments"); return NULL; }
    return n;
}

static Node *primary(Parser *p)
{
    Token t = p->token;
    if (t.kind == TK_PLUS || t.kind == TK_MINUS) {
        advance(p);
        return operation(p, t.kind, expression(p, 35), NULL);
    }
    if (t.kind == TK_NUMBER) {
        if (!isfinite(t.number)) { fail(p, ERROR_NUM, "Number is not finite"); return NULL; }
        Node *n = new_node(p, NODE_NUMBER);
        if (n) n->as.number = t.number;
        advance(p);
        return n;
    }
    if (t.kind == TK_STRING) {
        Node *n = new_node(p, NODE_TEXT);
        if (!n) return NULL;
        n->as.text = malloc(t.length);
        if (!n->as.text) { fail(p, ERROR_MEMORY, "Out of memory"); return NULL; }
        size_t j = 0;
        for (size_t i = 1; i + 1 < t.length; ++i) {
            n->as.text[j++] = t.start[i];
            if (t.start[i] == '"' && t.start[i + 1] == '"') ++i;
        }
        n->as.text[j] = '\0';
        advance(p);
        return n;
    }
    if (t.kind == TK_LPAREN) {
        advance(p);
        Node *n = expression(p, 0);
        if (p->token.kind != TK_RPAREN) { fail(p, ERROR_PARSE, "Expected ')'"); return NULL; }
        advance(p);
        return n;
    }
    if (t.kind == TK_WORD) {
        advance(p);
        if (p->token.kind == TK_LPAREN) return parse_call(p, t);
        if (word_is(t, "TRUE") || word_is(t, "FALSE")) {
            Node *n = new_node(p, NODE_NUMBER);
            if (n) n->as.number = word_is(t, "TRUE") ? 1 : 0;
            return n;
        }
        CellAddress a;
        if (!token_address(p, t, &a)) {
            /* A token shaped like an address but invalid (A0, overflow) is REF. */
            bool has_digit = false;
            for (size_t i = 0; i < t.length; ++i)
                if (isdigit((unsigned char)t.start[i])) has_digit = true;
            fail(p, has_digit ? ERROR_REF : ERROR_NAME, "Invalid reference or unknown name");
            return NULL;
        }
        if (p->token.kind == TK_COLON) {
            advance(p);
            CellAddress b;
            if (p->token.kind != TK_WORD || !token_address(p, p->token, &b)) {
                fail(p, ERROR_REF, "Expected a range endpoint"); return NULL;
            }
            advance(p);
            Node *n = new_node(p, NODE_RANGE);
            if (!n) return NULL;
            n->as.range.first = (CellAddress){a.row < b.row ? a.row : b.row, a.col < b.col ? a.col : b.col};
            n->as.range.last = (CellAddress){a.row > b.row ? a.row : b.row, a.col > b.col ? a.col : b.col};
            for (size_t r = n->as.range.first.row; r <= n->as.range.last.row; ++r)
                for (size_t c = n->as.range.first.col; c <= n->as.range.last.col; ++c)
                    if (!add_dependency(p, (CellAddress){r, c})) return NULL;
            return n;
        }
        Node *n = new_node(p, NODE_REFERENCE);
        if (!n || !add_dependency(p, a)) return NULL;
        n->as.reference = a.row * p->formula->cols + a.col;
        return n;
    }
    fail(p, ERROR_PARSE, "Expected a number, reference, string or function");
    return NULL;
}

static int precedence(TokenKind kind)
{
    switch (kind) {
    case TK_EQ: case TK_NE: case TK_LT: case TK_LE: case TK_GT: case TK_GE: return 10;
    case TK_PLUS: case TK_MINUS: return 20;
    case TK_STAR: case TK_SLASH: return 30;
    case TK_POWER: return 40;
    default: return -1;
    }
}

/* Precedence climbing keeps grammar policy in one place. Exponentiation is
 * right-associative; unary minus binds below exponentiation (-2^2 == -4). */
static Node *expression(Parser *p, int minimum_precedence)
{
    if (p->error) return NULL;
    if (++p->nesting > MAX_DEPTH) { fail(p, ERROR_LIMIT, "Formula nesting is too deep"); --p->nesting; return NULL; }
    Node *left = primary(p);
    while (left && !p->error) {
        if (p->token.kind == TK_PERCENT) {
            advance(p);
            left = operation(p, TK_PERCENT, left, NULL);
            continue;
        }
        TokenKind op = p->token.kind;
        int prec = precedence(op);
        if (prec < minimum_precedence) break;
        advance(p);
        Node *right = expression(p, op == TK_POWER ? prec : prec + 1);
        if (!right) { left = NULL; break; }
        left = operation(p, op, left, right);
    }
    --p->nesting;
    return left;
}

Formula *formula_parse(const char *source, size_t rows, size_t cols,
                       ErrorCode *error, char *detail, size_t capacity)
{
    if (error) *error = ERROR_NONE;
    if (detail && capacity) *detail = '\0';
    if (!source || !rows || !cols || rows > 1000000u / cols || strlen(source) > MAX_EXPRESSION) {
        if (error) *error = ERROR_LIMIT;
        return NULL;
    }
    Formula *f = calloc(1, sizeof(*f));
    if (!f) { if (error) *error = ERROR_MEMORY; return NULL; }
    f->rows = rows; f->cols = cols;
    Parser p = { .source = source, .cursor = source, .formula = f,
                 .detail = detail, .detail_capacity = capacity };
    p.seen = calloc(rows * cols, 1);
    if (!p.seen) { formula_destroy(f); if (error) *error = ERROR_MEMORY; return NULL; }
    if (*p.cursor == '=') ++p.cursor;
    advance(&p);
    f->root = expression(&p, 0);
    if (!p.error && p.token.kind != TK_END) fail(&p, ERROR_PARSE, "Unexpected trailing input");
    free(p.seen);
    if (p.error || !f->root) {
        if (error) *error = p.error ? p.error : ERROR_PARSE;
        formula_destroy(f);
        return NULL;
    }
    return f;
}

void formula_destroy(Formula *f)
{
    if (!f) return;
    Node *n = f->allocations;
    while (n) {
        Node *next = n->allocation_next;
        if (n->kind == NODE_TEXT) free(n->as.text);
        if (n->kind == NODE_CALL) free(n->as.call.args);
        free(n); n = next;
    }
    free(f->dependencies);
    free(f);
}

const size_t *formula_dependencies(const Formula *f, size_t *count)
{
    if (count) *count = f ? f->dependency_count : 0;
    return f ? f->dependencies : NULL;
}
