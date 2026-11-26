#ifndef ONR_H
#define ONR_H

#include <onn.h>

/* Edit rules subset of ONR Language */

bool evaluate_edit_rule(object* o, void* d);


/* The ONR Language evaluator */

bool evaluate_onr_rule(object* o, void* d);

#endif
