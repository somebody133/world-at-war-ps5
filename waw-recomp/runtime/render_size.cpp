// MW2_RENDER=<w>x<h>: the frame the title draws, in place of the console's
// 1280x720, and so the picture's shape (render_size.h).
//
// The title takes its sizes from no video mode: R_VideoSizes writes the
// console's own, a 1024x600 scene and a 1280x720 frame, whenever the mode is
// high definition, and R_SetVidConfig gives the picture an aspect of 16/9 or
// 4/3 by the mode's widescreen flag alone. Everything after reads the
// vidConfig it makes: D3D's back buffer and render targets are made at its
// sizes, and the views' projections, the HUD's and the menus' placement and
// the cinematics' letterbox follow its aspect -- the PC game's engine, which
// draws at any shape. So the sizes are written after R_VideoSizes, and the
// aspect after R_SetVidConfig: the frame's width over its height, square
// pixels, and the scene's pixel aspect from it. A cinematic is letterboxed by
// the title itself, whole between black bars.
//
// MW2_SCENE=<w>x<h> is the scene by itself, under whichever frame: the title
// stretches it over the frame as it does the console's, and works its pixel
// aspect out of the two sizes on its own.
//
// A 2D picture made for the console's 16:9 screen and drawn over the whole
// frame -- a loading screen, a menu's background, a full-screen overlay --
// covers the frame instead of stretching to it: it is as large as the frame
// where the shapes differ, and what spills over is cut, as a 16:9 picture on a
// 16:10 screen is cut at its sides. It is one whose every texture was loaded
// from a file: a copy of the screen (a render target), which the menus blur
// behind them, is drawn over the frame too, and must be left whole.
//
// The menus lay some things out over the screen's width in their own units,
// which they take as 640 + 213.333 * dvarbool(widescreen): 640 for 4:3 and
// 853.33 for 16:9, the console's two shapes -- the experience bar's width,
// for one, which ran off a 16:10 screen. A constant a menu expression
// multiplies dvarbool(widescreen) by is scaled by the share of the way from
// 4:3 to 16:9 the picture's shape is (UI_EvaluateStatement): 0.6 at 16:10,
// which makes that width 768, the 16:10 screen's. dvarbool(widescreen) itself
// stays 1: the menus also test it, the loading screen's bar for one, and a
// test truncates what it is given to a whole number.
//
// With the console's frame none of this does anything.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "render_size.h"
#include "env.h"
#include "log.h"

#include <cctype>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

namespace
{
    constexpr float kConsoleAspect = 16.0f / 9.0f;

    // The vidConfig's fields
    constexpr uint32_t kSceneWidth = 0, kSceneHeight = 4, kFrameWidth = 8, kFrameHeight = 12;
    constexpr uint32_t kAspect = 28, kScenePixelAspect = 32, kFramePixelAspect = 36;
    // R_VideoSizes's
    constexpr uint32_t kHiDef = 1, kScene = 8, kFrame = 16;
    // A Material's and a GfxImage's, on the 360 (launcher/zone/defs/iw4_assets.h)
    constexpr uint32_t kMaterialTextureCount = 57, kMaterialTextureTable = 68;
    constexpr uint32_t kTextureDefSize = 12, kTextureDefImage = 8;
    constexpr uint32_t kImageCategory = 58, kLoadedFromFile = 3;   // IMG_CATEGORY_LOAD_FROM_FILE
    // R_DrawStretchPic's material, past its eight floats, in the caller's
    // parameter area
    constexpr uint32_t kStretchPicMaterial = 92;
    // An expression's Statement_s, its ExpressionSupportingData's static dvar
    // list, a StaticDvar { dvar_t*, name }, and an Operand { dataType, value }
    constexpr uint32_t kStatementSupportingData = 8, kSupportingStaticDvars = 12, kStaticDvarName = 4;
    constexpr uint32_t kOperandInt = 0, kOperandFloat = 1;

    float AsFloat(uint32_t bits) { float f; std::memcpy(&f, &bits, 4); return f; }
    uint32_t Bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

}

// The titles whose frame may be another size of the console's shape, their
// sizes being theirs to be given (R_VideoSizes, or what Advanced Warfare
// hands R_SetVidConfig) and the picture's shape not: the three seen to lay
// their menus and HUD out in a 960x540 frame (a K56). Not World at War's, which
// was never seen to: a PlayStation 5's 1080p was made that way once, and a
// player's game broke with it.
#ifndef MW2_PS5
#define SIZES_OF_THE_CONSOLES_SHAPE
#endif

bool render::SmallGpu()
{
    static const bool small = [] {
        if (env::Text("MW2_SMALL_GPU"))
        {
            const bool on = env::Flag("MW2_SMALL_GPU");
            LOGI("render: the graphics chip is %s as a small one (MW2_SMALL_GPU)", on ? "drawn for" : "not drawn for");
            return on;
        }
        return false;
    }();
    return small;
}

render::Size render::Frame()
{
    static const Size frame = [] {
        const char* asked = env::Text("MW2_RENDER");
#ifdef SIZES_OF_THE_CONSOLES_SHAPE
        if (!asked && SmallGpu())
        {
            LOGI("render: a small graphics chip draws a %ux%u frame; MW2_RENDER=%ux%u keeps the console's",
                 kSmallFrame.width, kSmallFrame.height, kConsoleFrame.width, kConsoleFrame.height);
            return kSmallFrame;
        }
#endif
        if (!asked) return kConsoleFrame;
        const std::optional<Size> size = Parse(asked);
        if (!size || !FrameValid(*size))
        {
            LOGW("render: MW2_RENDER=%s is not a size the title can draw at (640x360 to 1280x800, "
                 "a whole number of 16 pixels wide and 4 tall); it draws the console's 1280x720", asked);
            return kConsoleFrame;
        }
#ifdef SIZES_OF_THE_CONSOLES_SHAPE
        // The sizes are this title's to be given (R_VideoSizes) and the
        // picture's shape is not: a frame of the console's shape, then,
        // which the title lays out as it does the console's.
        if (size->width * kConsoleFrame.height == size->height * kConsoleFrame.width)
        {
            if (*size != kConsoleFrame)
            {
                const Size scene = Scene(*size);
                LOGI("render: the title draws a %ux%u frame and a %ux%u scene (MW2_RENDER)",
                     size->width, size->height, scene.width, scene.height);
            }
            return *size;
        }
#endif
        LOGW("render: the " MW2_TITLE_NAME " cannot be given another size than the console's; "
             "MW2_RENDER=%s is left out", asked);
        return kConsoleFrame;
    }();
    return frame;
}

bool render::Picture43()
{
    static const bool on = [] {
        if (!env::Flag("MW2_PICTURE_43")) return false;
        LOGI("render: the 4:3 picture (MW2_PICTURE_43): the title is told the TV is not widescreen, and the "
             "picture is shown at 4:3 between black bars");
        return true;
    }();
    return on;
}

bool render::VideoWidescreen() { return Widescreen(Frame()) && !Picture43(); }

render::Size render::Shown(Size image)
{
    return Picture43() && Widescreen(image) ? Size{ 4, 3 } : image;
}

render::Size render::SceneAsked()
{
    static const Size scene = [] {
        const Size frame = Frame();
        const Size own = Scene(frame);
        const char* asked = env::Text("MW2_SCENE");
        // "console" is the console's own on any chip, in a title that takes
        // another scene or not: what the app's whole scene asks for, which
        // knows no title's sizes.
        if (asked && !std::strcmp(asked, "console")) return own;
        if (!asked && frame == kSmallFrame && !env::Text("MW2_RENDER"))
        {
            LOGI("render: a small graphics chip draws a %ux%u scene under its %ux%u frame; MW2_SCENE=%ux%u for the"
                 " frame's own", kSmallScene.width, kSmallScene.height, frame.width, frame.height, own.width, own.height);
            return kSmallScene;
        }
        if (!asked) return own;
        const std::optional<Size> size = Parse(asked);
        if (!size || !SceneValid(*size, frame))
        {
            LOGW("render: MW2_SCENE=%s is not a scene the title can draw under a %ux%u frame (512x300 to "
                 "%ux%u, a whole number of 16 pixels wide and 2 tall); it draws %ux%u",
                 asked, frame.width, frame.height, own.width, own.height, own.width, own.height);
            return own;
        }
        if (*size != own)
            LOGI("render: the title draws a %ux%u scene under its %ux%u frame (MW2_SCENE)",
                 size->width, size->height, frame.width, frame.height);
        return *size;
    }();
    return scene;
}

GUEST_HOOK(T_R_VideoSizes)
{
    const uint32_t config = ctx.r3.u32;
    GUEST_ORIG(T_R_VideoSizes)(ctx, base);
    const render::Size frame = render::Frame();
    const render::Size scene = render::SceneAsked();
    if ((frame == render::kConsoleFrame && scene == render::kConsoleScene) || !PPC_LOAD_U8(config + kHiDef)) return;
    PPC_STORE_U32(config + kScene, scene.width);
    PPC_STORE_U32(config + kScene + 4, scene.height);
    PPC_STORE_U32(config + kFrame, frame.width);
    PPC_STORE_U32(config + kFrame + 4, frame.height);
}

// Advanced Warfare writes the console's sizes where it starts its renderer,
// with no call to R_VideoSizes, and hands them to the function that makes
// the vidConfig of them (title.h): the scene and the frame are put into what
// that is handed, and the function and what the start-up does with the same
// sizes after it then see them.

// The frame's shape: Modern Warfare 2's alone, the scene above being all
// that has been located in Modern Warfare 3 (title.h).
