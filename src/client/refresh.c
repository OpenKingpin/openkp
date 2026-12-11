/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program; if not, write to the Free Software Foundation, Inc.,
51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
*/

// Main windowed and fullscreen graphics interface module. This module
// is used for both the software and OpenGL rendering versions of the
// Quake refresh engine.


#include "client.h"

// Console variables that we need to access from this module
cvar_t      *vid_geometry;
cvar_t      *vid_modelist;
cvar_t      *vid_fullscreen;
cvar_t      *_vid_fullscreen;

const vid_driver_t  *vid;

#define MODE_GEOMETRY   1
#define MODE_FULLSCREEN 2
#define MODE_MODELIST   4

static int  mode_changed;

/*
==========================================================================

HELPER FUNCTIONS

==========================================================================
*/

// 640x480 800x600 1024x768
// 640x480@75
// 640x480@75:32
// 640x480:32@75
bool VID_GetFullscreen(vrect_t *rc, int *freq_p, int *depth_p)
{
    unsigned long w, h, freq, depth;
    char *s;
    int mode;

    // fill in default parameters
    rc->x = 0;
    rc->y = 0;
    rc->width = 640;
    rc->height = 480;

    if (freq_p)
        *freq_p = 0;
    if (depth_p)
        *depth_p = 0;

    if (!vid_modelist || !vid_fullscreen)
        return false;

    s = vid_modelist->string;
    while (Q_isspace(*s))
        s++;
    if (!*s)
        return false;

    mode = 1;
    while (1) {
        if (!strncmp(s, "desktop", 7)) {
            s += 7;
            if (*s && !Q_isspace(*s)) {
                Com_DPrintf("Mode %d is malformed\n", mode);
                return false;
            }
            w = h = freq = depth = 0;
        } else {
            w = strtoul(s, &s, 10);
            if (*s != 'x' && *s != 'X') {
                Com_DPrintf("Mode %d is malformed\n", mode);
                return false;
            }
            h = strtoul(s + 1, &s, 10);
            freq = depth = 0;
            if (*s == '@') {
                freq = strtoul(s + 1, &s, 10);
                if (*s == ':') {
                    depth = strtoul(s + 1, &s, 10);
                }
            } else if (*s == ':') {
                depth = strtoul(s + 1, &s, 10);
                if (*s == '@') {
                    freq = strtoul(s + 1, &s, 10);
                }
            }
        }
        if (mode == vid_fullscreen->integer) {
            break;
        }
        while (Q_isspace(*s))
            s++;
        if (!*s) {
            Com_DPrintf("Mode %d not found\n", vid_fullscreen->integer);
            return false;
        }
        mode++;
    }

    // sanity check
    if (w < 320 || w > 8192 || h < 240 || h > 8192 || freq > 1000 || depth > 32) {
        Com_DPrintf("Mode %lux%lu@%lu:%lu doesn't look sane\n", w, h, freq, depth);
        return false;
    }

    rc->width = w;
    rc->height = h;

    if (freq_p)
        *freq_p = freq;
    if (depth_p)
        *depth_p = depth;

    return true;
}

// 640x480
// 640x480+0
// 640x480+0+0
// 640x480-100-100
bool VID_GetGeometry(vrect_t *rc)
{
    unsigned long w, h;
    long x, y;
    char *s;

    // fill in default parameters
    rc->x = 0;
    rc->y = 0;
    rc->width = 640;
    rc->height = 480;

    if (!vid_geometry)
        return false;

    s = vid_geometry->string;
    if (!*s)
        return false;

    w = strtoul(s, &s, 10);
    if (*s != 'x' && *s != 'X') {
        Com_DPrintf("Geometry string is malformed\n");
        return false;
    }
    h = strtoul(s + 1, &s, 10);
    x = y = 0;
    if (*s == '+' || *s == '-') {
        x = strtol(s, &s, 10);
        if (*s == '+' || *s == '-') {
            y = strtol(s, &s, 10);
        }
    }

    // sanity check
    if (w < 320 || w > 8192 || h < 240 || h > 8192) {
        Com_DPrintf("Geometry %lux%lu doesn't look sane\n", w, h);
        return false;
    }

    rc->x = x;
    rc->y = y;
    rc->width = w;
    rc->height = h;

    return true;
}

void VID_SetGeometry(const vrect_t *rc)
{
    char buffer[MAX_QPATH];

    if (!vid_geometry)
        return;

    Q_snprintf(buffer, sizeof(buffer), "%dx%d%+d%+d",
               rc->width, rc->height, rc->x, rc->y);
    Cvar_SetByVar(vid_geometry, buffer, FROM_CODE);
}

static bool factory_geometry(const vrect_t *rc)
{
    const char *def;
    size_t n;

    if (rc->width == 640 && rc->height == 480)
        return true;

    def = vid_geometry->default_string;
    if (!def || !vid_geometry->string)
        return false;

    n = strlen(def);
    if (strncmp(vid_geometry->string, def, n))
        return false;
    return vid_geometry->string[n] == 0 ||
           vid_geometry->string[n] == '+' ||
           vid_geometry->string[n] == '-';
}

void VID_AdoptDesktop(int screen_w, int screen_h)
{
    vrect_t rc;
    int w, h;

    if (!vid_geometry || !vid_fullscreen || vid_fullscreen->integer)
        return;
    if (screen_w < 640 || screen_h < 480)
        return;

    // A span this wide and this short is two monitors glued together.
    if (screen_w > 4096 && screen_h < 1600)
        return;

    if (!VID_GetGeometry(&rc)) {
        rc.x = 0;
        rc.y = 0;
        rc.width = 640;
        rc.height = 480;
    }
    if (!factory_geometry(&rc))
        return;

    w = min(screen_w & ~1, 8192);
    h = min(screen_h & ~1, 8192);
    if (w == rc.width && h == rc.height)
        return;

    Com_Printf("Display is %dx%d.\n", w, h);
    rc.x = 0;
    rc.y = 0;
    rc.width = w;
    rc.height = h;
    VID_SetGeometry(&rc);
}

static void VID_Size_f(void)
{
    vrect_t rc;
    int w, h;

    if (Cmd_Argc() != 3) {
        Com_Printf("Usage: vid_size <width> <height>\n");
        return;
    }

    w = atoi(Cmd_Argv(1));
    h = atoi(Cmd_Argv(2));
    if (w < 320 || w > 8192 || h < 240 || h > 8192) {
        Com_Printf("vid_size %dx%d doesn't look sane\n", w, h);
        return;
    }

    if (!VID_GetGeometry(&rc)) {
        rc.x = 0;
        rc.y = 0;
    }
    rc.width = w;
    rc.height = h;

    if (vid_fullscreen && vid_fullscreen->integer)
        Cvar_Set("vid_fullscreen", "0");
    VID_SetGeometry(&rc);
}

void VID_ToggleFullscreen(void)
{
    if (!vid_fullscreen || !_vid_fullscreen)
        return;

    if (!vid_fullscreen->integer) {
        if (!_vid_fullscreen->integer) {
            Cvar_Set("_vid_fullscreen", "1");
        }
        Cbuf_AddText(&cmd_buffer, "set vid_fullscreen $_vid_fullscreen\n");
    } else {
        Cbuf_AddText(&cmd_buffer, "set vid_fullscreen 0\n");
    }
}

/*
==========================================================================

LOADING / SHUTDOWN

==========================================================================
*/

#ifdef _WIN32
extern const vid_driver_t   vid_win32wgl;
#endif

#if USE_WIN32EGL
extern const vid_driver_t   vid_win32egl;
#endif

#if USE_WAYLAND
extern const vid_driver_t   vid_wayland;
#endif

#if USE_X11
extern const vid_driver_t   vid_x11;
#endif

#if USE_SDL
extern const vid_driver_t   vid_sdl;
#endif

static const vid_driver_t *const vid_drivers[] = {
#ifdef _WIN32
    &vid_win32wgl,
#endif
#if USE_WIN32EGL
    &vid_win32egl,
#endif
#if USE_WAYLAND
    &vid_wayland,
#endif
#if USE_X11
    &vid_x11,
#endif
#if USE_SDL
    &vid_sdl,
#endif
    NULL
};

/*
============
CL_RunResfresh
============
*/
void CL_RunRefresh(void)
{
    if (!cls.ref_initialized) {
        return;
    }

    vid->pump_events();

    if (mode_changed) {
        if (mode_changed & MODE_FULLSCREEN) {
            vid->set_mode();
            if (vid_fullscreen->integer) {
                Cvar_Set("_vid_fullscreen", vid_fullscreen->string);
            }
        } else {
            if (vid_fullscreen->integer) {
                if (mode_changed & MODE_MODELIST) {
                    vid->set_mode();
                }
            } else {
                if (mode_changed & MODE_GEOMETRY) {
                    vid->set_mode();
                }
            }
        }
        mode_changed = 0;
    }

    if (cvar_modified & CVAR_REFRESH) {
        CL_RestartRefresh(true);
        cvar_modified &= ~CVAR_REFRESH;
    } else if (cvar_modified & CVAR_FILES) {
        CL_RestartRefresh(false);
        cvar_modified &= ~CVAR_FILES;
    }
}

static void vid_geometry_changed(cvar_t *self)
{
    mode_changed |= MODE_GEOMETRY;
}

static void vid_fullscreen_changed(cvar_t *self)
{
    mode_changed |= MODE_FULLSCREEN;
}

static void vid_modelist_changed(cvar_t *self)
{
    mode_changed |= MODE_MODELIST;
}

static void vid_driver_g(genctx_t *ctx)
{
    for (int i = 0; vid_drivers[i]; i++)
        Prompt_AddMatch(ctx, vid_drivers[i]->name);
}

#if USE_REF_VULKAN
refcfg_t r_config;
const ref_export_t *re = &ref_gl;

static void r_backend_g(genctx_t *ctx)
{
    Prompt_AddMatch(ctx, "gl");
    Prompt_AddMatch(ctx, "vulkan");
}

bool R_IsVulkan(void)
{
    return re == &ref_vk;
}

bool R_Init(bool total) { return re->Init(total); }
void R_Shutdown(bool total) { re->Shutdown(total); }
void R_BeginRegistration(const char *map) { re->BeginRegistration(map); }
qhandle_t R_RegisterModel(const char *name) { return re->RegisterModel(name); }
qhandle_t R_RegisterImage(const char *name, imagetype_t type, imageflags_t flags) { return re->RegisterImage(name, type, flags); }
void R_SetSky(const char *name, float rotate, bool autorotate, const vec3_t axis) { re->SetSky(name, rotate, autorotate, axis); }
void R_EndRegistration(void) { re->EndRegistration(); }
void R_RenderFrame(const refdef_t *fd) { re->RenderFrame(fd); }
void R_LightPoint(const vec3_t origin, vec3_t light) { re->LightPoint(origin, light); }
void R_ClearColor(void) { re->ClearColor(); }
void R_SetAlpha(float alpha) { re->SetAlpha(alpha); }
void R_SetColor(uint32_t color) { re->SetColor(color); }
void R_SetClipRect(const clipRect_t *clip) { re->SetClipRect(clip); }
float R_ClampScale(cvar_t *var) { return re->ClampScale(var); }
void R_SetScale(float scale) { re->SetScale(scale); }
void R_DrawChar(int x, int y, int flags, int ch, qhandle_t font) { re->DrawChar(x, y, flags, ch, font); }
int R_DrawString(int x, int y, int flags, size_t maxChars, const char *string, qhandle_t font) { return re->DrawString(x, y, flags, maxChars, string, font); }
void R_DrawSizedString(int x, int y, int cw, int ch, int flags, const char *string, qhandle_t font) { re->DrawSizedString(x, y, cw, ch, flags, string, font); }
bool R_GetPicSize(int *w, int *h, qhandle_t pic) { return re->GetPicSize(w, h, pic); }
void R_DrawPic(int x, int y, qhandle_t pic) { re->DrawPic(x, y, pic); }
void R_DrawStretchPic(int x, int y, int w, int h, qhandle_t pic) { re->DrawStretchPic(x, y, w, h, pic); }
void R_DrawKeepAspectPic(int x, int y, int w, int h, qhandle_t pic) { re->DrawKeepAspectPic(x, y, w, h, pic); }
void R_DrawStretchRaw(int x, int y, int w, int h) { re->DrawStretchRaw(x, y, w, h); }
void R_UpdateRawPic(int pic_w, int pic_h, const uint32_t *pic) { re->UpdateRawPic(pic_w, pic_h, pic); }
void R_TileClear(int x, int y, int w, int h, qhandle_t pic) { re->TileClear(x, y, w, h, pic); }
void R_DrawFill8(int x, int y, int w, int h, int c) { re->DrawFill8(x, y, w, h, c); }
void R_DrawFill32(int x, int y, int w, int h, uint32_t color) { re->DrawFill32(x, y, w, h, color); }
void R_BeginFrame(void) { re->BeginFrame(); }
void R_EndFrame(void) { re->EndFrame(); }
void R_ModeChanged(int width, int height, int flags) { re->ModeChanged(width, height, flags); }
bool R_VideoSync(void) { return re->VideoSync(); }
r_opengl_config_t R_GetGLConfig(void) { return re->GetGLConfig(); }
unsigned R_GetDriverMask(void) { return re->GetDriverMask(); }
#endif

/*
============
CL_InitRefresh
============
*/
void CL_InitRefresh(void)
{
    char *modelist;
    int i;

    if (cls.ref_initialized) {
        return;
    }

    Cvar_Get("vid_ref", "gl", CVAR_ROM);
#if USE_REF_VULKAN
    cvar_t *r_backend = Cvar_Get("r_backend", "gl", CVAR_ARCHIVE | CVAR_REFRESH);
    r_backend->generator = r_backend_g;
    if (!Q_stricmp(r_backend->string, "vulkan"))
        re = &ref_vk;
    else
        re = &ref_gl;
#endif

    // Create the video variables so we know how to start the graphics drivers
    cvar_t *vid_driver = Cvar_Get("vid_driver", "", CVAR_REFRESH);
    vid_driver->generator = vid_driver_g;
    vid_fullscreen = Cvar_Get("vid_fullscreen", "0", CVAR_ARCHIVE);
    _vid_fullscreen = Cvar_Get("_vid_fullscreen", "1", CVAR_ARCHIVE);
    vid_geometry = Cvar_Get("vid_geometry", VID_GEOMETRY, CVAR_ARCHIVE);

    if (vid_fullscreen->integer) {
        Cvar_Set("_vid_fullscreen", vid_fullscreen->string);
    } else if (!_vid_fullscreen->integer) {
        Cvar_Set("_vid_fullscreen", "1");
    }

    Com_SetLastError("No available video driver");

    // Try to initialize selected driver first
    bool ok = false;
    for (i = 0; vid_drivers[i]; i++) {
        if (!strcmp(vid_drivers[i]->name, vid_driver->string)) {
            vid = vid_drivers[i];
            ok = R_Init(true);
            break;
        }
    }

    if (!vid_drivers[i] && vid_driver->string[0]) {
        Com_Printf("No such video driver: %s.\n"
                   "Available video drivers: ", vid_driver->string);
        for (int j = 0; vid_drivers[j]; j++) {
            if (j)
                Com_Printf(", ");
            Com_Printf("%s", vid_drivers[j]->name);
        }
        Com_Printf(".\n");
    }

    // Fall back to other available drivers
    if (!ok) {
        int tried = i;
        for (i = 0; vid_drivers[i]; i++) {
            if (i == tried || !vid_drivers[i]->probe || !vid_drivers[i]->probe())
                continue;
#if USE_REF_VULKAN
            if (R_IsVulkan() && !vid_drivers[i]->vk_create_surface)
                continue;
#endif
            vid = vid_drivers[i];
            if ((ok = R_Init(true)))
                break;
        }
        Cvar_Reset(vid_driver);
    }

#if USE_REF_VULKAN
    if (!ok && R_IsVulkan()) {
        Com_EPrintf("Vulkan initialization failed (%s), falling back to OpenGL.\n",
                    Com_GetLastError());
        re = &ref_gl;
        Cvar_Set("r_backend", "gl");
        for (i = 0; vid_drivers[i]; i++) {
            if (!vid_drivers[i]->probe || !vid_drivers[i]->probe())
                continue;
            vid = vid_drivers[i];
            if ((ok = R_Init(true)))
                break;
        }
    }
#endif

    if (!ok)
        Com_Error(ERR_FATAL, "Couldn't initialize refresh: %s", Com_GetLastError());

    modelist = vid->get_mode_list();
    vid_modelist = Cvar_Get("vid_modelist", modelist, 0);
    Z_Free(modelist);

    vid->set_mode();

    cls.ref_initialized = true;

    vid_geometry->changed = vid_geometry_changed;
    vid_fullscreen->changed = vid_fullscreen_changed;
    vid_modelist->changed = vid_modelist_changed;
    Cmd_AddCommand("vid_size", VID_Size_f);

    mode_changed = 0;

    // Initialize the rest of graphics subsystems
    V_Init();
    SCR_Init();
    UI_Init();

    SCR_RegisterMedia();
    Con_RegisterMedia();

    cvar_modified &= ~(CVAR_FILES | CVAR_REFRESH);
}

/*
============
CL_ShutdownRefresh
============
*/
void CL_ShutdownRefresh(void)
{
    if (!cls.ref_initialized) {
        return;
    }

    // Shutdown the rest of graphics subsystems
    V_Shutdown();
    SCR_Shutdown();
    UI_Shutdown();

    vid_geometry->changed = NULL;
    vid_fullscreen->changed = NULL;
    vid_modelist->changed = NULL;
    Cmd_RemoveCommand("vid_size");

    R_Shutdown(true);

    vid = NULL;

    cls.ref_initialized = false;

    // no longer active
    cls.active = ACT_MINIMIZED;

    Z_LeakTest(TAG_RENDERER);
}
