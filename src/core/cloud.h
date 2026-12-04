/* The CloudStream account (Supabase) and the favorites it keeps: the same email and password
   made on the phone, and one row of favorites per user (favorites_backup). The TV's engine
   favorites are tagged _cloud in the library; a sync merges the two lists both ways, so a
   favorite added here reaches the phone and one added there appears here. */
#ifndef SB_CLOUD_H
#define SB_CLOUD_H
int  cloud_signed_in(void);
const char *cloud_uid(void);
const char *cloud_email(void);
void cloud_init(void);       /* at start: a kept session syncs a moment later */
void cloud_tick(void);       /* once a frame: refresh the token, pull, push when due */
void cloud_on_resume(void);  /* back in front: pull the account's favorites */
void cloud_touch(void);      /* a favorite changed on this TV: push it shortly */
void cloud_sync_now(void);   /* Settings: sync now */
void cloud_sign_in(const char *email, const char *password, void (*cb)(int ok, const char *err, void *ud), void *ud);
void cloud_sign_out(void);
unsigned cloud_serial(void); /* bumps when the account or the favorites change what Settings shows */
#endif
