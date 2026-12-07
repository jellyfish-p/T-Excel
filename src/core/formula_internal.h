#ifndef TEXCEL_FORMULA_INTERNAL_H
#define TEXCEL_FORMULA_INTERNAL_H

#include "texcel/formula.h"

/* Private AST representation shared by parsing and evaluation. */
typedef enum {
    TK_END, TK_NUMBER, TK_WORD, TK_STRING, TK_PLUS, TK_MINUS, TK_STAR,
    TK_SLASH, TK_POWER, TK_PERCENT, TK_LPAREN, TK_RPAREN, TK_COMMA,
    TK_COLON, TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE, TK_INVALID
} TokenKind;
typedef enum { NODE_NUMBER, NODE_TEXT, NODE_REFERENCE, NODE_RANGE,
               NODE_UNARY, NODE_BINARY, NODE_CALL } NodeKind;
typedef enum { FN_SUM, FN_AVERAGE, FN_MIN, FN_MAX, FN_COUNT, FN_IF,
               FN_ABS, FN_ROUND, FN_AND, FN_OR, FN_NOT } Function;
typedef struct Node Node;
struct Node {
    NodeKind kind;
    unsigned depth;
    Node *allocation_next;
    union {
        double number;
        char *text;
        size_t reference;
        struct { CellAddress first, last; } range;
        struct { TokenKind op; Node *left, *right; } operation;
        struct { Function function; Node **args; size_t count; } call;
    } as;
};
struct Formula {
    Node *root, *allocations;
    size_t rows, cols, node_count;
    size_t *dependencies, dependency_count, dependency_capacity;
};

#endif
