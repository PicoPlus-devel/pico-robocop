/*
 * The controllers onto the cabinet; see rc_input.h. From pico-salamander's
 * sal_input.c (after pico-1943's c1943_input.c).
 */
#include "rc_input.h"

#include "rc.h"

/* A coin switch is a pulse: held this many frames. */
#define COIN_FRAMES 6

void rc_pads_reset(rc_pads_t *s)
{
    s->prev = s->prev2 = ~0u;
    s->select_used = s->select2_used = 1;
    s->coin = s->coin2 = 0;
    s->wait_release = 1;
}

uint32_t rc_pads_roles(uint32_t pad, int snes_layout)
{
    if (snes_layout)
        return pad;
    uint32_t r = pad & ~(uint32_t)(RC_PAD_A | RC_PAD_B | RC_PAD_Y);
    if (pad & RC_PAD_B)
        r |= RC_PAD_Y;
    if (pad & RC_PAD_A)
        r |= RC_PAD_B;
    if (pad & RC_PAD_Y)
        r |= RC_PAD_A;
    return r;
}

/* One player's buttons by role (rc_pads_roles()) to the cabinet's. */
static uint32_t player(uint32_t pad, int rapid, int rapid_phase, int xy_b3)
{
    uint32_t in = 0;
    if (pad & RC_PAD_RIGHT)
        in |= RC_IN_RIGHT;
    if (pad & RC_PAD_LEFT)
        in |= RC_IN_LEFT;
    if (pad & RC_PAD_DOWN)
        in |= RC_IN_DOWN;
    if (pad & RC_PAD_UP)
        in |= RC_IN_UP;
    if ((pad & RC_PAD_Y) && (!rapid || rapid_phase))
        in |= RC_IN_B1;
    if (pad & RC_PAD_B)
        in |= RC_IN_B2;
    if (pad & (RC_PAD_A | RC_PAD_X))
        in |= xy_b3 ? RC_IN_B3 : RC_IN_B1;
    return in;
}

uint32_t rc_pads_map(rc_pads_t *s, uint32_t p1, uint32_t p2, uint32_t g1, uint32_t g2, int rapid, int *settings,
                     int *fps)
{
    const uint32_t combo = RC_PAD_SELECT | RC_PAD_START;
    const uint32_t pushed = p1 & ~s->prev;
    s->frame++;
    *settings = (p1 & combo) == combo && (s->prev & combo) != combo;
    *fps = (p1 & RC_PAD_START) && (pushed & RC_PAD_A);

    if (p1 & RC_PAD_SELECT)
    {
        if (p1 & ~(uint32_t)RC_PAD_SELECT)
            s->select_used = 1;
    }
    else if (s->prev & RC_PAD_SELECT)
    {
        if (!s->select_used)
            s->coin = COIN_FRAMES;
        s->select_used = 0;
    }
    if (pushed & RC_PAD_COIN)
        s->coin = COIN_FRAMES;
    /* the second controller's SELECT: a coin in the second slot */
    if (p2 & RC_PAD_SELECT)
    {
        if (p2 & ~(uint32_t)RC_PAD_SELECT)
            s->select2_used = 1;
    }
    else if (s->prev2 & RC_PAD_SELECT)
    {
        if (!s->select2_used)
            s->coin2 = COIN_FRAMES;
        s->select2_used = 0;
    }
    s->prev = p1;
    s->prev2 = p2;

    if (s->wait_release)
    {
        s->wait_release = (p1 | p2) != 0;
        s->coin = s->coin2 = 0;
        return 0;
    }

    uint32_t in = 0;
    if (s->coin > 0)
    {
        s->coin--;
        in |= RC_IN_COIN1;
    }
    if (s->coin2 > 0)
    {
        s->coin2--;
        in |= RC_IN_COIN2;
    }
    if (p1 & RC_PAD_SELECT)
        return in; /* a modifier combination, not game input */
    if (p2 & RC_PAD_SELECT)
        p2 = g2 = 0; /* the same on the second controller */

    const int rapid_phase = (s->frame & 4) != 0;
    if ((p1 & RC_PAD_START) && !(p1 & RC_PAD_A))
        in |= RC_IN_START1;
    if ((p2 & RC_PAD_START) || (p1 & RC_PAD_START2))
        in |= RC_IN_START2;
    /* while START is held, A toggles the frame rate: the face buttons, which
     * may play A on another role, do not play */
    if (p1 & RC_PAD_START)
        g1 &= ~(uint32_t)(RC_PAD_A | RC_PAD_B | RC_PAD_X | RC_PAD_Y);
    in |= player(g1, rapid, rapid_phase, s->xy_b3);
    in |= RC_IN_P2(player(g2, rapid, rapid_phase, s->xy_b3));
    return in;
}
