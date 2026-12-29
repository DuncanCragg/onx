# ONX `REVISIT` notes: concerns and suggested solutions

Based on the 81 `REVISIT` matches at commit `b383f43`. Similar and minor ones are grouped, so this is not a line-by-line list. These are suggestions only: none has been implemented or tested.

## Do first

- **RFM69 key, frequency and power** (`radio-rfm69.c`): these are hard-coded. Move them to per-board config and keep the real key out of the repo.
- **RFM69 transmit length** (`radio-rfm69.c`): write to the FIFO only if the read returned a positive length. Name the maximum once, so the off-by-one question has one answer.
- **`user_in` global and its assumptions** (`user-2d.h`, drawing code, `onx-u.c`): pass an event struct to the user evaluator as its data argument, and have drawing code take touch coordinates from that.

## ONN and ONP

- **Multiple devices:** either declare one device per object for now, or loop over the list everywhere. Prefer the former, stated in one place.
- **Local or remote with no object:** treat a missing object as neither.
- **`UID`/`Ver`/`Timer` duplication:** nested paths end up in `property_item()`, so the earlier copy in the string reader looks removable. `Devices` is only handled in the string reader, so it stays.
- **Array trick:** use a macro that wraps the arguments in an array and counts them, so callers drop the trailing 0.
- **Fetch once without observing:** add a one-shot request to ONP. The `peek` reads avoid subscribing, but don't fetch.
- **Refresh on remote fetch:** reply with the current state, then queue the evaluator and let normal notification send any change.
- **Notifications:** merge the identical "none" and "data" cases, and keep a small list of alerting UIDs per target.
- **Expired timer:** time can pass between checks, so treat it as due now.
- **Copying object text to the stack:** have the parser work from start and length without modifying the input.

## UI and apps

- **Link types** (`user-2d-widgets.c`): delete the `""`, which the loop never reads, and count the array entries for the loop. Keep one maximum in the header for `page.links.types`, with a compile-time check that the list fits.
- **`"list"` link type:** it is valid, because `home`, `notes` and others have `list` in their `is`. The comment can go.
- **200-paragraph limit:** show a "more not shown" line, or only measure paragraphs near the viewport.
- **Build time and timezone:** pass them in from the build.

## Hardware and logging

- **`INPUT_Connect` on an output** (`nrf52/gpio.c`): it leaves the input buffer on, so the pin's real level can be read back. If no output pin is read back, disconnect it. Otherwise keep it and say why in a comment.
- **Memgrind `clear`** (`nrf52/mem.c`): don't erase entries. Record a mark, give each allocation a sequence number, and report only what is newer than the mark. Frees still find their records, so there are no false warnings.
- **Touch glitch** (`touch-cst816s.c`): the `x+y==0` filter is a reasonable fix. To remove the cause, check the CST816S datasheet for the settings that control which events raise the interrupt. It is not verified that any of them stops the button-press ones, so only pursue this if the filter drops real touches or releases.
- **Fixed delays:** wait on a ready flag with a timeout, or comment the datasheet figure that justifies the delay.
- **Narrow logging:** add a few log levels.
- **`serial_loop()` and watchdog calls in the database:** put them in one "still busy" hook.
