#ifndef ONT_H
#define ONT_H

#include <onn.h>

/* Default, hard-coded behaviour or logic evaluators */

bool evaluate_light_logic(object* o, void* d);

bool evaluate_bcs_logic(object* o, void* d);

bool evaluate_clock_sync_logic(object* o, void* d);

bool evaluate_clock_logic(object* o, void* d);

/* Apply a paragraph's user-owned edit intent. Other evaluators that change
   paragraph text must update ver-edit in the same transaction themselves. */
bool evaluate_para_requests(object* o, void* d);

#endif
