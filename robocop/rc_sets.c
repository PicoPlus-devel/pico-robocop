/*
 * The ROM sets, from MAME's dataeast/dec0.cpp. The files are found by size
 * and CRC32 (romload.c), so their names are only for messages.
 *
 * RoboCop: MAME's robocop (World, revision 4) and its clones robocopw (World,
 * revision 3), robocopj (Japan), robocopu (US, revision 1) and robocopu0 (US,
 * revision 0), in that order of preference: they differ in the 68000's
 * program and the sound program. The bootleg robocopb, which runs without
 * the HuC6280, is not offered. The two PROMs of the set are not needed.
 *
 * A file that versions share is listed once, for all of them: the loader
 * matches by CRC and would otherwise find the same file twice. MAME's merged
 * robocop.zip holds every version (the clones in subfolders); a split or
 * non-merged set holds one.
 *
 * The DIP switches start at MAME's defaults. A menu offers the coinage, the
 * demonstration sound and the game's own switches, but not the cabinet and
 * the flipped picture (a cocktail table's).
 */
#include "rc.h"

#define N(a) (uint8_t)(sizeof(a) / sizeof((a)[0]))

#define V0 0x001
#define V1 0x002
#define V2 0x004
#define V3 0x008
#define V4 0x010

/* Generated from MAME's ROM_START blocks: ROM_LOAD16_BYTE files go to the
 * even or odd region at half their offset. */
static const rc_romfile_t files_robocop[] = {
    {"en_24_mb7124e.a2", 0xb8e2ca98, 0x200, RC_R_SUB, 0x01e00, 0x00000, 0},
    {"ep23", 0xa77e4ab1, 0x10000, RC_R_CHARS, 0x00000, 0x00000, 0},
    {"ep22", 0x9fbd6903, 0x10000, RC_R_CHARS, 0x10000, 0x00000, 0},
    {"ep20", 0x1d8d38b8, 0x10000, RC_R_TILES1, 0x00000, 0x00000, 0},
    {"ep21", 0x187929b2, 0x10000, RC_R_TILES1, 0x10000, 0x00000, 0},
    {"ep18", 0xb6580b5e, 0x10000, RC_R_TILES1, 0x20000, 0x00000, 0},
    {"ep19", 0x9bad01c7, 0x10000, RC_R_TILES1, 0x30000, 0x00000, 0},
    {"ep14", 0xca56ceda, 0x8000, RC_R_TILES2, 0x00000, 0x00000, 0},
    {"ep15", 0xa945269c, 0x8000, RC_R_TILES2, 0x08000, 0x00000, 0},
    {"ep16", 0xe7fa4d58, 0x8000, RC_R_TILES2, 0x10000, 0x00000, 0},
    {"ep17", 0x84aae89d, 0x8000, RC_R_TILES2, 0x18000, 0x00000, 0},
    {"ep07", 0x495d75cf, 0x10000, RC_R_SPRITES, 0x00000, 0x00000, 0},
    {"ep06", 0xa2ae32e2, 0x8000, RC_R_SPRITES, 0x10000, 0x00000, 0},
    {"ep11", 0x62fa425a, 0x10000, RC_R_SPRITES, 0x20000, 0x00000, 0},
    {"ep10", 0xcce3bd95, 0x8000, RC_R_SPRITES, 0x30000, 0x00000, 0},
    {"ep09", 0x11bed656, 0x10000, RC_R_SPRITES, 0x40000, 0x00000, 0},
    {"ep08", 0xc45c7b4c, 0x8000, RC_R_SPRITES, 0x50000, 0x00000, 0},
    {"ep13", 0x8fca9f28, 0x10000, RC_R_SPRITES, 0x60000, 0x00000, 0},
    {"ep12", 0x3cd1d0c3, 0x8000, RC_R_SPRITES, 0x70000, 0x00000, 0},
    {"ep02", 0x711ce46f, 0x10000, RC_R_OKI, 0x00000, 0x00000, 0},
    {"ep05-4.11c", 0x29c35379, 0x10000, RC_R_MAIN_EVEN, 0x00000, 0x00000, V0},
    {"ep01-4.11b", 0x77507c69, 0x10000, RC_R_MAIN_ODD, 0x00000, 0x00000, V0},
    {"ep04-3", 0x39181778, 0x10000, RC_R_MAIN_EVEN, 0x10000, 0x00000, V0 | V1 | V2},
    {"ep00-3", 0xe128541f, 0x10000, RC_R_MAIN_ODD, 0x10000, 0x00000, V0 | V1 | V2},
    {"ep03-3", 0x5b164b24, 0x8000, RC_R_SOUND, 0x08000, 0x00000, V0 | V1 | V2},
    {"ep05-3", 0xba69bf84, 0x10000, RC_R_MAIN_EVEN, 0x00000, 0x00000, V1},
    {"ep01-3", 0x2a9f6e2c, 0x10000, RC_R_MAIN_ODD, 0x00000, 0x00000, V1},
    {"em05-1.c11", 0x954ea8f4, 0x10000, RC_R_MAIN_EVEN, 0x00000, 0x00000, V2},
    {"em01-1.b12", 0x1b87b622, 0x10000, RC_R_MAIN_ODD, 0x00000, 0x00000, V2},
    {"ep05-1", 0x8de5cb3d, 0x10000, RC_R_MAIN_EVEN, 0x00000, 0x00000, V3},
    {"ep01-1", 0xb3c6bc02, 0x10000, RC_R_MAIN_ODD, 0x00000, 0x00000, V3},
    {"ep04", 0xc38b9d18, 0x10000, RC_R_MAIN_EVEN, 0x10000, 0x00000, V3 | V4},
    {"ep00", 0x374c91aa, 0x10000, RC_R_MAIN_ODD, 0x10000, 0x00000, V3 | V4},
    {"ep03", 0x1089eab8, 0x8000, RC_R_SOUND, 0x08000, 0x00000, V3 | V4},
    {"ep05", 0xc465bdd8, 0x10000, RC_R_MAIN_EVEN, 0x00000, 0x00000, V4},
    {"ep01", 0x1352d36e, 0x10000, RC_R_MAIN_ODD, 0x00000, 0x00000, V4},
}; /* 36 files */


#define DIP_HELP(text) text ". Saving restarts game"
#define DIP(label, text, port, mask, names, values) {label, DIP_HELP(text), port, mask, N(values), names, values}

/* DEC0_COIN_SETTING */
static const char *const coin_names[] = {"3 coins, 1 credit", "2 coins, 1 credit", "1 coin, 1 credit",
                                         "1 coin, 2 credits"};
static const uint8_t coin_a_values[] = {0x00, 0x01, 0x03, 0x02};
static const uint8_t coin_b_values[] = {0x00, 0x04, 0x0c, 0x08};
static const char *const off_on_names[] = {"Off", "On"};
static const uint8_t demo_values[] = {0x00, 0x20};
static const char *const energy_names[] = {"Low", "Medium", "High", "Very high"};
static const uint8_t energy_values[] = {0x01, 0x03, 0x02, 0x00};
static const char *const difficulty_names[] = {"Easy", "Normal", "Hard", "Hardest"};
static const uint8_t difficulty_values[] = {0x08, 0x0c, 0x04, 0x00};
static const char *const no_yes_names[] = {"No", "Yes"};
static const uint8_t continue_values[] = {0x00, 0x10};
static const char *const low_high_names[] = {"Low", "High"};
static const uint8_t bonus_energy_values[] = {0x00, 0x20};
static const char *const brink_names[] = {"Normal", "Less"};
static const uint8_t brink_values[] = {0x40, 0x00};

static const rc_dip_t dips_robocop[] = {
    DIP("Coin A", "Coin slot 1", RC_DIP_DSW1, 0x03, coin_names, coin_a_values),
    DIP("Coin B", "Coin slot 2", RC_DIP_DSW1, 0x0c, coin_names, coin_b_values),
    DIP("Demo sounds", "Sound in attract", RC_DIP_DSW1, 0x20, off_on_names, demo_values),
    DIP("Player energy", "Energy at start", RC_DIP_DSW2, 0x03, energy_names, energy_values),
    DIP("Difficulty", "Game difficulty", RC_DIP_DSW2, 0x0c, difficulty_names, difficulty_values),
    DIP("Allow continue", "Continue a game", RC_DIP_DSW2, 0x10, no_yes_names, continue_values),
    DIP("Bonus stage energy", "Bonus stage energy", RC_DIP_DSW2, 0x20, low_high_names,
        bonus_energy_values),
    DIP("Brink time", "Invincible time", RC_DIP_DSW2, 0x40, brink_names, brink_values),
};

const rc_set_info_t rc_sets[RC_SET_COUNT] = {
    [RC_SET_ROBOCOP] =
        {
            .title = "RoboCop",
            .folder = "ROBOCOP",
            .mameset = "robocop",
            .variant_set = {"robocop", "robocopw", "robocopj", "robocopu", "robocopu0"},
            .variant_name = {"World, revision 4", "World, revision 3", "Japan", "US, revision 1",
                             "US, revision 0"},
            .nvariants = 5,
            .files = files_robocop,
            .nfiles = N(files_robocop),
            .region_size =
                {
                    [RC_R_MAIN_EVEN] = 0x30000,
                    [RC_R_MAIN_ODD] = 0x30000,
                    [RC_R_SOUND] = 0x10000,
                    [RC_R_SUB] = 0x10000,
                    [RC_R_CHARS] = 0x20000,
                    [RC_R_TILES1] = 0x40000,
                    [RC_R_TILES2] = 0x20000,
                    [RC_R_SPRITES] = 0x80000,
                    [RC_R_OKI] = 0x40000,
                },
            .dips = dips_robocop,
            .ndips = N(dips_robocop),
            /* SW1: 1 coin 1 credit both, the unused switch off, demo sounds
             * on, not flipped, upright; SW2: all off */
            .dsw = {0x7f, 0xff},
        },
};

const rc_dip_t *rc_variant_dips(rc_set_id_t set, int variant, int *count)
{
    (void)variant;
    *count = rc_sets[set].ndips;
    return rc_sets[set].dips;
}

void rc_dip_defaults(rc_set_id_t set, int variant, uint8_t *ports)
{
    (void)variant;
    for (int p = 0; p < RC_DIP_PORTS; p++)
        ports[p] = rc_sets[set].dsw[p];
}

int rc_dip_choice(const rc_dip_t *d, const uint8_t *ports)
{
    for (int c = 0; c < d->count; c++)
        if ((ports[d->port] & d->mask) == d->values[c])
            return c;
    return -1;
}

void rc_dip_select(const rc_dip_t *d, uint8_t *ports, int choice)
{
    ports[d->port] = (uint8_t)((ports[d->port] & ~d->mask) | d->values[choice]);
}

rc_files_t rc_variant_files(rc_set_id_t set, int v)
{
    const rc_set_info_t *s = &rc_sets[set];
    rc_files_t m = 0;
    for (int i = 0; i < s->nfiles; i++)
        if (!s->files[i].variants || (s->files[i].variants & (1u << v)))
            m |= (rc_files_t)1 << i;
    return m;
}

int rc_variant_found(rc_set_id_t set, rc_files_t found)
{
    for (int v = 0; v < rc_sets[set].nvariants; v++)
    {
        const rc_files_t need = rc_variant_files(set, v);
        if ((found & need) == need)
            return v;
    }
    return -1;
}

int rc_variant_nearest(rc_set_id_t set, rc_files_t found)
{
    int best = 0, best_missing = 1000;
    for (int v = 0; v < rc_sets[set].nvariants; v++)
    {
        const rc_files_t missing = rc_variant_files(set, v) & ~found;
        const int n = __builtin_popcountll(missing);
        if (n < best_missing)
        {
            best_missing = n;
            best = v;
        }
    }
    return best;
}
