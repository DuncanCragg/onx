#ifndef USER_2D_LIMIT_H
#define USER_2D_LIMIT_H

/*
 * How often the user evaluator may run, depending on what triggered it.
 * Header-only so it can be tested on the host; needs <stdint.h>, <stdbool.h>
 * and the USER_EVENT_* codes (from onx-u.h) to be included first.
 *
 *   TOUCH, BUTTON   always run: the person is waiting.
 *
 *   anything else   waits while a finger is down (touch has priority),
 *                   looking again every USER_RETRY_WHILE_TOUCHED_MS.
 *
 *   NONE_AL         (an object we're showing changed) at most every
 *                   USER_ALERT_MIN_MS, counted from the last *alert-driven*
 *                   evaluation, not from any evaluation: a touch that causes a
 *                   change mustn't make that change wait for the limit to run out.
 *
 *   LOG             at most every USER_LOG_MIN_MS, likewise.
 *
 * When an event can't run now, user_event_throttle() says when to try again.
 * For the rate limits that is exactly when it will be allowed, so a deferred
 * event that's replayed runs, rather than being deferred a second time.
 */

#define USER_ALERT_MIN_MS             250
#define USER_LOG_MIN_MS               500
#define USER_RETRY_WHILE_TOUCHED_MS   130

typedef struct {
  uint32_t last_alert;
  uint32_t last_log;
} user_eval_times;

// 0 if user_event may run now (and notes that it did), else the time (ms) to try again.

static inline uint32_t user_event_throttle(uint8_t user_event, uint32_t now, bool touched, user_eval_times* t){

  const bool other = (user_event!=USER_EVENT_TOUCH && user_event!=USER_EVENT_BUTTON);

  uint32_t retry_at=0;

  if(other && touched) retry_at=now+USER_RETRY_WHILE_TOUCHED_MS;

  if(user_event==USER_EVENT_NONE_AL){
    const uint32_t ready=t->last_alert+USER_ALERT_MIN_MS;
    if(now < ready && ready > retry_at) retry_at=ready;
  }
  if(user_event==USER_EVENT_LOG){
    const uint32_t ready=t->last_log+USER_LOG_MIN_MS;
    if(now < ready && ready > retry_at) retry_at=ready;
  }

  if(retry_at) return retry_at;

  if(user_event==USER_EVENT_NONE_AL) t->last_alert=now;
  if(user_event==USER_EVENT_LOG)     t->last_log=now;

  return 0;
}

#endif
