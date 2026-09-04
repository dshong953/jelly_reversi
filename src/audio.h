#ifndef JELLY_REVERSI_AUDIO_H
#define JELLY_REVERSI_AUDIO_H

typedef enum {
    SFX_CLICK = 0,
    SFX_ATTACK,
    SFX_HIT,
    SFX_DEATH,
    SFX_ITEM_APPLY,
    SFX_ITEM_USE,
    SFX_START,
    SFX_PLACE,
    SFX_SUMMON,
    SFX_FLIP,
    SFX_FOCUS,
    SFX_FANFARE,
    SFX_RESULT_FANFARE,
    SFX_RESULT_FANFARE_FLAT,
    SFX_RESULT_LOSE,
    SFX_POISON_TICK,
    SFX_COUNT
} SfxId;

void Audio_Init(void);
void Audio_Shutdown(void);
void Audio_Update(void);
void Audio_SetMuted(int muted);
void Audio_Play(SfxId id);
void Audio_PlayFlip(void);

#endif
