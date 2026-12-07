#ifndef TEXCEL_UI_H
#define TEXCEL_UI_H

#include "texcel/sheet.h"

/* UI borrows *sheet and may replace it after a successful open. */
int ui_run(Sheet **sheet, const char *initial_path);

#endif
