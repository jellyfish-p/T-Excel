#include "texcel/sheet.h"
#include "texcel/formula.h"
#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct { size_t *items, count, capacity; } IndexVector;
typedef struct {
    char *raw, *detail;
    Formula *formula;
    Value value;
    ErrorCode parse_error;
    IndexVector dependents;
    size_t index, lowlink;
    bool dirty, on_stack;
} Cell;
typedef struct { size_t id, next_dependency; } Frame;
struct Sheet {
    size_t rows, cols, count;
    Cell *cells;
    /* All traversal memory is reserved on creation. Recalculation cannot fail
     * midway through a committed edit due to an allocation failure. */
    size_t *dirty_ids, *component_stack;
    Frame *frames;
    size_t dirty_count, changed_count;
    unsigned batch_depth;
    RecalcStats stats;
};

static char *copy_string(const char *text)
{
    size_t length = strlen(text) + 1;
    char *copy = malloc(length);
    if (copy) memcpy(copy, text, length);
    return copy;
}

static bool valid(const Sheet *sheet, size_t row, size_t col)
{
    return sheet && row < sheet->rows && col < sheet->cols;
}

static bool reserve_edge(IndexVector *v)
{
    if (v->count < v->capacity) return true;
    size_t capacity = v->capacity ? v->capacity * 2 : 4;
    size_t *items = realloc(v->items, capacity * sizeof(*items));
    if (!items) return false;
    v->items = items; v->capacity = capacity;
    return true;
}

static void remove_edge(IndexVector *v, size_t target)
{
    for (size_t i = 0; i < v->count; ++i)
        if (v->items[i] == target) {
            v->items[i] = v->items[--v->count];
            return;
        }
}

Sheet *sheet_create(size_t rows, size_t cols)
{
    if (!rows || !cols || cols > TEXCEL_MAX_CELLS || rows > TEXCEL_MAX_CELLS / cols) return NULL;
    Sheet *sheet = calloc(1, sizeof(*sheet));
    if (!sheet) return NULL;
    sheet->rows = rows; sheet->cols = cols; sheet->count = rows * cols;
    sheet->cells = calloc(sheet->count, sizeof(*sheet->cells));
    sheet->dirty_ids = malloc(sheet->count * sizeof(*sheet->dirty_ids));
    sheet->component_stack = malloc(sheet->count * sizeof(*sheet->component_stack));
    sheet->frames = malloc(sheet->count * sizeof(*sheet->frames));
    if (!sheet->cells || !sheet->dirty_ids || !sheet->component_stack || !sheet->frames) {
        sheet_destroy(sheet); return NULL;
    }
    return sheet;
}

void sheet_destroy(Sheet *sheet)
{
    if (!sheet) return;
    if (sheet->cells) {
        for (size_t i = 0; i < sheet->count; ++i) {
            free(sheet->cells[i].raw);
            free(sheet->cells[i].detail);
            free(sheet->cells[i].dependents.items);
            formula_destroy(sheet->cells[i].formula);
        }
    }
    free(sheet->cells); free(sheet->dirty_ids);
    free(sheet->component_stack); free(sheet->frames); free(sheet);
}

size_t sheet_rows(const Sheet *sheet) { return sheet ? sheet->rows : 0; }
size_t sheet_cols(const Sheet *sheet) { return sheet ? sheet->cols : 0; }

/* Reverse-edge breadth-first propagation visits each affected cell once.
 * Existing dirty nodes already had their descendants visited in this batch. */
static void invalidate(Sheet *sheet, size_t id)
{
    if (sheet->cells[id].dirty) return;
    size_t start = sheet->dirty_count;
    sheet->cells[id].dirty = true;
    sheet->dirty_ids[sheet->dirty_count++] = id;
    for (size_t i = start; i < sheet->dirty_count; ++i) {
        const IndexVector *v = &sheet->cells[sheet->dirty_ids[i]].dependents;
        for (size_t j = 0; j < v->count; ++j) {
            size_t next = v->items[j];
            if (!sheet->cells[next].dirty) {
                sheet->cells[next].dirty = true;
                sheet->dirty_ids[sheet->dirty_count++] = next;
            }
        }
    }
}

static Value literal(const char *raw)
{
    if (!raw || !*raw) return value_empty();
    if (*raw == '\'') return value_text(raw + 1);
    const char *start = raw;
    while (isspace((unsigned char)*start)) ++start;
    if (*start) {
        char *end;
        double number = strtod(start, &end);
        if (end != start) {
            while (isspace((unsigned char)*end)) ++end;
            if (!*end) return value_number(number);
        }
    }
    return value_text(raw);
}

static Value resolve(void *context, size_t id)
{
    Sheet *sheet = context;
    return id < sheet->count ? sheet->cells[id].value : value_error(ERROR_REF);
}

static void evaluate_cell(Sheet *sheet, size_t id, bool cyclic)
{
    Cell *cell = &sheet->cells[id];
    ++sheet->stats.evaluated_cells;
    if (cyclic) {
        cell->value = value_error(ERROR_CYCLE);
        ++sheet->stats.cycle_cells;
    } else if (cell->formula) {
        cell->value = formula_evaluate(cell->formula, resolve, sheet);
        ++sheet->stats.formula_evaluations;
    } else if (cell->parse_error) cell->value = value_error(cell->parse_error);
    else cell->value = literal(cell->raw);
}

static bool has_self_reference(const Cell *cell, size_t id)
{
    size_t count;
    const size_t *deps = formula_dependencies(cell->formula, &count);
    for (size_t i = 0; i < count; ++i) if (deps[i] == id) return true;
    return false;
}

/* Iterative Tarjan finds exact strongly connected components. Edges point from
 * a formula to its prerequisites, so components leave the stack in evaluation
 * order. Only real cycle members are forced to #CYCLE!; downstream IF/COUNT
 * can still handle an erroneous input according to their normal semantics.
 * Neither sheet depth nor a long dependency chain consumes the C call stack. */
static void recalculate_dirty(Sheet *sheet)
{
    size_t revision = sheet->stats.revision;
    sheet->stats = (RecalcStats){ .changed_cells = sheet->changed_count,
                                .revision = revision + (sheet->dirty_count ? 1 : 0) };
    size_t serial = 0, stack_count = 0;
    for (size_t i = 0; i < sheet->dirty_count; ++i) {
        Cell *cell = &sheet->cells[sheet->dirty_ids[i]];
        cell->index = cell->lowlink = 0; cell->on_stack = false;
    }
    for (size_t root = 0; root < sheet->dirty_count; ++root) {
        size_t id = sheet->dirty_ids[root];
        if (sheet->cells[id].index) continue;
        size_t depth = 1;
        sheet->frames[0] = (Frame){ id, 0 };
        sheet->cells[id].index = sheet->cells[id].lowlink = ++serial;
        sheet->cells[id].on_stack = true;
        sheet->component_stack[stack_count++] = id;
        while (depth) {
            Frame *frame = &sheet->frames[depth - 1];
            Cell *cell = &sheet->cells[frame->id];
            size_t count;
            const size_t *deps = formula_dependencies(cell->formula, &count);
            if (frame->next_dependency < count) {
                size_t child_id = deps[frame->next_dependency++];
                Cell *child = &sheet->cells[child_id];
                if (!child->dirty) continue;
                if (!child->index) {
                    child->index = child->lowlink = ++serial;
                    child->on_stack = true;
                    sheet->component_stack[stack_count++] = child_id;
                    sheet->frames[depth++] = (Frame){ child_id, 0 };
                } else if (child->on_stack && child->index < cell->lowlink) cell->lowlink = child->index;
                continue;
            }
            if (cell->lowlink == cell->index) {
                size_t first = stack_count - 1;
                while (sheet->component_stack[first] != frame->id) --first;
                bool cyclic = stack_count - first > 1 || has_self_reference(cell, frame->id);
                for (size_t j = first; j < stack_count; ++j) {
                    size_t member = sheet->component_stack[j];
                    sheet->cells[member].on_stack = false;
                    evaluate_cell(sheet, member, cyclic);
                }
                stack_count = first;
            }
            --depth;
            if (depth) {
                Cell *parent = &sheet->cells[sheet->frames[depth - 1].id];
                if (cell->lowlink < parent->lowlink) parent->lowlink = cell->lowlink;
            }
        }
    }
    for (size_t i = 0; i < sheet->dirty_count; ++i) sheet->cells[sheet->dirty_ids[i]].dirty = false;
    sheet->dirty_count = sheet->changed_count = 0;
}

/* An edit is prepared before any observable state changes: parse the new AST,
 * copy raw input and reserve every reverse-edge slot. Only after all allocations
 * succeed do we unlink the old graph and publish the new cell. */
bool sheet_set(Sheet *sheet, size_t row, size_t col, const char *input)
{
    if (!valid(sheet, row, col) || !input || strlen(input) > TEXCEL_MAX_INPUT) return false;
    size_t id = row * sheet->cols + col;
    Cell *cell = &sheet->cells[id];
    if (strcmp(cell->raw ? cell->raw : "", input) == 0) {
        if (!sheet->batch_depth) sheet->stats = (RecalcStats){ .revision = sheet->stats.revision };
        return true;
    }
    char *raw = *input ? copy_string(input) : NULL;
    if (*input && !raw) return false;
    Formula *formula = NULL;
    ErrorCode parse_error = ERROR_NONE;
    char detail_buffer[192] = "";
    char *detail = NULL;
    if (*input == '=') {
        formula = formula_parse(input, sheet->rows, sheet->cols,
                                &parse_error, detail_buffer, sizeof(detail_buffer));
        if (parse_error == ERROR_MEMORY) { free(raw); return false; }
        if (*detail_buffer) {
            detail = copy_string(detail_buffer);
            if (!detail) { free(raw); formula_destroy(formula); return false; }
        }
    }
    size_t count;
    const size_t *deps = formula_dependencies(formula, &count);
    for (size_t i = 0; i < count; ++i) {
        if (!reserve_edge(&sheet->cells[deps[i]].dependents)) {
            free(raw); free(detail); formula_destroy(formula); return false;
        }
    }
    size_t old_count;
    const size_t *old_deps = formula_dependencies(cell->formula, &old_count);
    for (size_t i = 0; i < old_count; ++i) remove_edge(&sheet->cells[old_deps[i]].dependents, id);
    for (size_t i = 0; i < count; ++i) {
        IndexVector *v = &sheet->cells[deps[i]].dependents;
        v->items[v->count++] = id;
    }
    free(cell->raw); free(cell->detail); formula_destroy(cell->formula);
    cell->raw = raw; cell->detail = detail; cell->formula = formula; cell->parse_error = parse_error;
    ++sheet->changed_count;
    invalidate(sheet, id);
    if (!sheet->batch_depth) recalculate_dirty(sheet);
    return true;
}

const char *sheet_raw(const Sheet *sheet, size_t row, size_t col)
{
    if (!valid(sheet, row, col)) return "";
    const char *raw = sheet->cells[row * sheet->cols + col].raw;
    return raw ? raw : "";
}

Value sheet_value(const Sheet *sheet, size_t row, size_t col)
{
    return valid(sheet, row, col) ? sheet->cells[row * sheet->cols + col].value : value_error(ERROR_REF);
}

const char *sheet_error_detail(const Sheet *sheet, size_t row, size_t col)
{
    if (!valid(sheet, row, col)) return "Reference is outside the sheet";
    const Cell *cell = &sheet->cells[row * sheet->cols + col];
    if (cell->detail) return cell->detail;
    return cell->value.kind == VALUE_ERROR ? value_error_string(cell->value.error) : "";
}

void sheet_begin_batch(Sheet *sheet) { if (sheet && sheet->batch_depth < UINT_MAX) ++sheet->batch_depth; }
void sheet_end_batch(Sheet *sheet)
{
    if (sheet && sheet->batch_depth && --sheet->batch_depth == 0) recalculate_dirty(sheet);
}
void sheet_recalculate(Sheet *sheet)
{
    if (!sheet) return;
    /* Full recalculation is an explicit diagnostic command, not the edit path. */
    for (size_t i = 0; i < sheet->count; ++i) {
        if (!sheet->cells[i].dirty) {
            sheet->cells[i].dirty = true;
            sheet->dirty_ids[sheet->dirty_count++] = i;
        }
    }
    if (!sheet->batch_depth) recalculate_dirty(sheet);
}
RecalcStats sheet_stats(const Sheet *sheet) { return sheet ? sheet->stats : (RecalcStats){0}; }
size_t sheet_dependency_count(const Sheet *sheet, size_t row, size_t col)
{
    size_t count = 0;
    if (valid(sheet, row, col)) formula_dependencies(sheet->cells[row * sheet->cols + col].formula, &count);
    return count;
}
size_t sheet_dependent_count(const Sheet *sheet, size_t row, size_t col)
{
    return valid(sheet, row, col) ? sheet->cells[row * sheet->cols + col].dependents.count : 0;
}
void sheet_used_extent(const Sheet *sheet, size_t *rows, size_t *cols)
{
    size_t nr = 0, nc = 0;
    if (sheet) {
        for (size_t i = 0; i < sheet->count; ++i) {
            if (sheet->cells[i].raw) {
                size_t r = i / sheet->cols + 1, c = i % sheet->cols + 1;
                if (r > nr) nr = r;
                if (c > nc) nc = c;
            }
        }
    }
    if (rows) *rows = nr;
    if (cols) *cols = nc;
}
