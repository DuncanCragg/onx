#ifndef ONT_H
#define ONT_H

#include <onn.h>

/* Default, hard-coded behaviour or logic evaluators */

bool evaluate_light_logic(object* o, void* d);

bool evaluate_bcs_logic(object* o, void* d);

bool evaluate_clock_sync_logic(object* o, void* d);

bool evaluate_clock_logic(object* o, void* d);

/* Paragraph-specific evaluator lifecycle. */
bool evaluate_para_begin(object* o, void* d);
bool evaluate_para_requests(object* o, void* d);
bool evaluate_para_wrapup(object* o, void* d);

#endif
