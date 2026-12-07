#include "demo.h"
#include <stdio.h>

bool demo_populate(Sheet *sheet)
{
    static const struct { size_t row, col; const char *raw; } cells[] = {
        {0,0,"Sales plan"}, {0,3,"Q4 / 2026"}, {1,0,"Edit B4"}, {1,1,"See totals"},
        {2,0,"Product"}, {2,1,"Units"}, {2,2,"Price"}, {2,3,"Revenue"},
        {2,4,"Cost"}, {2,5,"Profit"}, {2,6,"Margin %"}, {2,7,"Status"},
        {3,0,"Keyboard"}, {3,1,"120"}, {3,2,"79"}, {3,4,"5400"},
        {4,0,"Mouse"}, {4,1,"240"}, {4,2,"39"}, {4,4,"4800"},
        {5,0,"Display"}, {5,1,"65"}, {5,2,"299"}, {5,4,"13000"},
        {6,0,"Dock"}, {6,1,"90"}, {6,2,"129"}, {6,4,"7200"},
        {7,0,"Headset"}, {7,1,"150"}, {7,2,"59"}, {7,4,"6000"},
        {9,0,"Total"}, {9,1,"=SUM(B4:B8)"}, {9,3,"=SUM(D4:D8)"},
        {9,4,"=SUM(E4:E8)"}, {9,5,"=SUM(F4:F8)"}, {9,6,"=ROUND(F10/D10*100,1)"},
        {12,0,"Assumptions"}, {13,0,"Tax rate"}, {13,1,"=20%"},
        {14,0,"Net profit"}, {14,1,"=ROUND(F10*(1-B14),2)"},
        {16,0,"中文输入"}, {16,1,"支持 UTF-8"}, {18,0,"F1: help"}, {18,3,"^S: save"}
    };
    bool ok = true;
    sheet_begin_batch(sheet);
    for (size_t i = 0; i < sizeof(cells) / sizeof(cells[0]); ++i)
        if (!sheet_set(sheet, cells[i].row, cells[i].col, cells[i].raw)) { ok = false; break; }
    for (size_t row = 3; ok && row <= 7; ++row) {
        char formula[128];
        size_t r = row + 1;
        snprintf(formula, sizeof(formula), "=B%zu*C%zu", r, r);
        ok = sheet_set(sheet, row, 3, formula);
        snprintf(formula, sizeof(formula), "=D%zu-E%zu", r, r);
        ok = ok && sheet_set(sheet, row, 5, formula);
        snprintf(formula, sizeof(formula), "=ROUND(F%zu/D%zu*100,1)", r, r);
        ok = ok && sheet_set(sheet, row, 6, formula);
        snprintf(formula, sizeof(formula), "=IF(F%zu>0,\"On track\",\"Review\")", r);
        ok = ok && sheet_set(sheet, row, 7, formula);
    }
    sheet_end_batch(sheet);
    return ok;
}
