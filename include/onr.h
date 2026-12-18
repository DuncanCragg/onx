#ifndef ONR_H
#define ONR_H

#include <onn.h>

/* The unified ONR rule evaluator. It handles both attached Rules:n: rules and
   notifying rule objects exposed through Alerted:. */
bool evaluate_onr_rule(object* o, void* d);

#endif
