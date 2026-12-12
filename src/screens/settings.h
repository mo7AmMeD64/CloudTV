#ifndef SB_SETTINGS_H
#define SB_SETTINGS_H
#include "core/app.h"
extern Screen setScreen;
void settings_open_about(void);
void settings_open_cloud(void);   /* Settings > Account (the accounts and their favorites) */
int  settings_apply_pref(const char *key, const char *value); /* a setting from outside (a phone): kept and applied as a change here is; 1 = it changed */
void settings_open_usb(void);     /* the USB notices: Playback, the USB drive's row */   /* the update notice: About, its first row */
void settings_addons_reload(void); /* the engine's extension set changed: the addon rows again */
/* the player's choices for one of its keys (seekStep, aspectMode, skipIntro, nextCard, subtitleSize, subsColor,
   subsOutlineColor, subsBgStyle, subsBright, subsAssStyle, seekPreviews, showChapters, seekPreviewsWait) and its default (the Player studio) */
int  settings_player_choices(const char *key, const char **values, const char **labels, int max, const char **def);
#endif
