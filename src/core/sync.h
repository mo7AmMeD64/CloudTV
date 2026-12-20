/* Keeping this TV in step with the CloudStream account, the new-episode notices and the board on screen
   rebuilt in place whenever something changed. */
#ifndef SB_SYNC_H
#define SB_SYNC_H
void sync_init(void);   /* at start, before the first screen */
void sync_tick(void);   /* once a frame */
#endif
