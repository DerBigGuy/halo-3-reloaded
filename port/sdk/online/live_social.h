// Host-only Guide snapshot. No credentials, session keys or audio.
#ifndef PORT_LIVE_SOCIAL_H
#define PORT_LIVE_SOCIAL_H
typedef struct {
    unsigned long long xuid;
    char gamertag[32], id[25], text[161];
    unsigned unread, muted;
} live_letter;
typedef struct {
    unsigned long long owner, leader;
    unsigned supported, connected, channel, members, offers, messages, local;
    char party[25];
    live_letter member[8], offer[8], message[32];
} live_social_view;
void live_social_snapshot(live_social_view *view);
void live_social_action(const char *action, unsigned long long owner, unsigned long long target, const char *id,
                        const char *text);
void guide_social_updated(void);
#endif
