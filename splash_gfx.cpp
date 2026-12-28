// The splash screen of the graphical menu
#include "menu_gfx.h"
#if FRENS_GFX_MENU
#include "splash_picture.h"
#include "repo_code.h"

void splashPage(MenuGfx::Splash &page)
{
    static const MenuGfx::Credit credits[] = {
        {"Based on", "MAME, B. McPhail"},
        {nullptr, "D. Haywood, O. Galibert"},
        {nullptr, "hap, AJR"},
        {"68000", "Karl Stenerud"},
        {"YM2203, YM3812", "J. Burczynski, T. Satoh"},
        {nullptr, "M. Okazaki, A. Giles"},
        {"Pico port", "@frenskefrens"},
        {"HDMI driver", "fliperama86"},
        {"NES/WII controllers", "@PaintYourDragon"},
        {nullptr, "@adafruit"},
    };
    page.picture = &splashPicture;
    page.clip = &splashPictureClip;
    page.title = "Pico-RoboCop";
    page.subtitle = "RoboCop arcade emulator";
    page.credits = credits;
    page.creditCount = sizeof(credits) / sizeof(credits[0]);
    page.link = "github.com/PicoPlus-devel/pico-robocop";
    page.repo = &repoCode;
}
#endif
