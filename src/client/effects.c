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
// cl_fx.c -- entity effects parsing and management

#include "client.h"
#include "shared/m_flash.h"

static void CL_LogoutEffect(const vec3_t org, int color);

static vec3_t avelocities[NUMVERTEXNORMALS];

static cvar_t *cl_lerp_lightstyles;
static cvar_t *cl_muzzlelight_time;

/*
==============================================================

LIGHT STYLE MANAGEMENT

==============================================================
*/

typedef struct {
    int     length;
    float   map[MAX_QPATH - 1];
} clightstyle_t;

static clightstyle_t    cl_lightstyles[MAX_LIGHTSTYLES];

static void CL_ClearLightStyles(void)
{
    memset(cl_lightstyles, 0, sizeof(cl_lightstyles));
}

/*
================
CL_SetLightStyle
================
*/
void CL_SetLightStyle(int index, const char *s)
{
    int     i;
    clightstyle_t   *ls;

    ls = &cl_lightstyles[index];
    ls->length = strlen(s);
    Q_assert(ls->length < MAX_QPATH);

    for (i = 0; i < ls->length; i++)
        ls->map[i] = (float)(s[i] - 'a') / (float)('m' - 'a');
}

/*
================
CL_AddLightStyles
================
*/
void CL_AddLightStyles(void)
{
    int     i, ofs = cl.time / 100;
    clightstyle_t   *ls;

    if (cl_lerp_lightstyles->integer) {
        float f = (cl.time % 100) * 0.01f;
        float b = 1.0f - f;

        for (i = 0, ls = cl_lightstyles; i < MAX_LIGHTSTYLES; i++, ls++) {
            float value = 1.0f;

            if (ls->length > 1)
                value = ls->map[ofs % ls->length] * b + ls->map[(ofs + 1) % ls->length] * f;
            else if (ls->length)
                value = ls->map[0];

            V_AddLightStyle(i, value);
        }
    } else {
        for (i = 0, ls = cl_lightstyles; i < MAX_LIGHTSTYLES; i++, ls++) {
            float value = ls->length ? ls->map[ofs % ls->length] : 1.0f;
            V_AddLightStyle(i, value);
        }
    }
}

/*
==============================================================

DLIGHT MANAGEMENT

==============================================================
*/

static cdlight_t       cl_dlights[MAX_DLIGHTS];

static void CL_ClearDlights(void)
{
    memset(cl_dlights, 0, sizeof(cl_dlights));
}

/*
===============
CL_AllocDlight
===============
*/
cdlight_t *CL_AllocDlight(int key)
{
    int     i;
    cdlight_t   *dl;

// first look for an exact key match
    if (key) {
        dl = cl_dlights;
        for (i = 0; i < MAX_DLIGHTS; i++, dl++) {
            if (dl->key == key) {
                memset(dl, 0, sizeof(*dl));
                dl->key = key;
                return dl;
            }
        }
    }

// then look for anything else
    dl = cl_dlights;
    for (i = 0; i < MAX_DLIGHTS; i++, dl++) {
        if (dl->die < cl.time) {
            memset(dl, 0, sizeof(*dl));
            dl->key = key;
            return dl;
        }
    }

    dl = &cl_dlights[0];
    memset(dl, 0, sizeof(*dl));
    dl->key = key;
    return dl;
}

/*
===============
CL_AddDLights
===============
*/
void CL_AddDLights(void)
{
    int         i;
    cdlight_t   *dl;

    dl = cl_dlights;
    for (i = 0; i < MAX_DLIGHTS; i++, dl++) {
        if (dl->die < cl.time)
            continue;
        V_AddLight(dl->origin, dl->radius,
                   dl->color[0], dl->color[1], dl->color[2]);
    }
}

// ==============================================================

/*
==============
CL_MuzzleFlash
==============
*/
void CL_MuzzleFlash(void)
{
    vec3_t      fv, rv;
    cdlight_t   *dl;
    centity_t   *pl;
    float       volume;
    char        soundname[MAX_QPATH];

#if USE_DEBUG
    if (developer->integer)
        CL_CheckEntityPresent(mz.entity, "muzzleflash");
#endif

    pl = &cl_entities[mz.entity];

    dl = CL_AllocDlight(mz.entity);
    VectorCopy(pl->current.origin,  dl->origin);
    AngleVectors(pl->current.angles, fv, rv, NULL);
    VectorMA(dl->origin, 18, fv, dl->origin);
    VectorMA(dl->origin, 16, rv, dl->origin);
    dl->radius = 100 * (2 - mz.silenced) + (Q_rand() & 31);
    dl->die = cl.time + Cvar_ClampInteger(cl_muzzlelight_time, 0, 1000);

    volume = 1.0f - 0.8f * mz.silenced;

    switch (mz.weapon) {
    case MZ_BLASTER:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/blastf1a.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_BLAST, (const vec3_t) { 27.0f, 7.4f, -6.6f }, 8.0f);
        break;
    case MZ_BLUEHYPERBLASTER:
        VectorSet(dl->color, 0, 0, 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/hyprbf1a.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_HYPERBLASTER:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/hyprbf1a.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_BLAST, (const vec3_t) { 23.5f, 6.0f, -6.0f }, 9.0f);
        break;
    case MZ_MACHINEGUN:
        VectorSet(dl->color, 1, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
        else
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 29.0f, 9.7f, -8.0f }, 12.0f);
        break;
    case MZ_SHOTGUN:
        VectorSet(dl->color, 1, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN) {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/shotgun/shotgf1b.wav"), volume, ATTN_NORM, 0);
            S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/shotgun/shotgr1b.wav"), volume, ATTN_NORM, 0.1f);
        } else {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/shotgf1b.wav"), volume, ATTN_NORM, 0);
            S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/shotgr1b.wav"), volume, ATTN_NORM, 0.1f);
        }
        CL_AddWeaponMuzzleFX(MFLASH_SHOTG, (const vec3_t) { 26.5f, 8.6f, -9.5f }, 12.0f);
        break;
    case MZ_SSHOTGUN:
        VectorSet(dl->color, 1, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/shotgun/sshotf1b.wav"), volume, ATTN_NORM, 0);
        else
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/sshotf1b.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_SHOTG2, (const vec3_t) { 25.0f, 7.0f, -5.5f }, 12.0f);
        break;
    case MZ_CHAINGUN1:
        dl->radius = 200 + (Q_rand() & 31);
        VectorSet(dl->color, 1, 0.25f, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
        else
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 29.0f, 9.7f, -10.0f }, 12.0f);
        break;
    case MZ_CHAINGUN2:
        dl->radius = 225 + (Q_rand() & 31);
        VectorSet(dl->color, 1, 0.5f, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN) {
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.05f);
        } else {
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.05f);
        }
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 29.0f, 9.7f, -10.0f }, 16.0f);
        break;
    case MZ_CHAINGUN3:
        dl->radius = 250 + (Q_rand() & 31);
        VectorSet(dl->color, 1, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN) {
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.033f);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machinegun/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.066f);
        } else {
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.033f);
            Q_snprintf(soundname, sizeof(soundname), "weapons/machgf%ib.wav", (Q_rand() % 5) + 1);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0.066f);
        }
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 29.0f, 9.7f, -10.0f }, 20.0f);
        break;
    case MZ_RAILGUN:
        VectorSet(dl->color, 0.5f, 0.5f, 1.0f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/railgf1a.wav"), volume, ATTN_NORM, 0);
        S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/railgr1b.wav"), volume, ATTN_NORM, 0.4f);
        CL_AddWeaponMuzzleFX(MFLASH_RAIL, (const vec3_t) { 20.0f, 5.2f, -7.0f }, 12.0f);
        break;
    case MZ_ROCKET:
        VectorSet(dl->color, 1, 0.5f, 0.2f);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN) {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/rocket_launcher/rl_fire.wav"), volume, ATTN_NORM, 0);
        } else {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/rocklf1a.wav"), volume, ATTN_NORM, 0);
            S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/rocklr1b.wav"), volume, ATTN_NORM, 0.1f);
        }
        CL_AddWeaponMuzzleFX(MFLASH_ROCKET, (const vec3_t) { 20.8f, 5.0f, -11.0f }, 10.0f);
        break;
    case MZ_GRENADE:
        VectorSet(dl->color, 1, 0.5f, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN) {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenade_launcher/gl_fire.wav"), volume, ATTN_NORM, 0);
        } else {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenlf1a.wav"), volume, ATTN_NORM, 0);
            S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/grenlr1b.wav"), volume, ATTN_NORM, 0.1f);
        }
        CL_AddWeaponMuzzleFX(MFLASH_LAUNCH, (const vec3_t) { 18.0f, 6.0f, -6.5f }, 9.0f);
        break;
    case MZ_BFG:
        VectorSet(dl->color, 0, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/bfg__f1y.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_BFG2:
        VectorSet(dl->color, 0, 1, 0);
        CL_AddWeaponMuzzleFX(MFLASH_BFG, (const vec3_t) { 18.0f, 8.0f, -7.5f }, 16.0f);
        break;

    case MZ_LOGIN:
        VectorSet(dl->color, 0, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("misc/tele1.wav"), 1, ATTN_NORM, 0);
        else
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenlf1a.wav"), 1, ATTN_NORM, 0);
        CL_LogoutEffect(pl->current.origin, 0xd0);  // green
        break;
    case MZ_LOGOUT:
        VectorSet(dl->color, 1, 0, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("misc/tele1.wav"), 1, ATTN_NORM, 0);
        else
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenlf1a.wav"), 1, ATTN_NORM, 0);
        CL_LogoutEffect(pl->current.origin, 0x40);  // red
        break;
    case MZ_RESPAWN:
        VectorSet(dl->color, 1, 1, 0);
        if (cls.serverProtocol == PROTOCOL_VERSION_KINGPIN)
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("misc/tele1.wav"), 1, ATTN_NORM, 0);
        else
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenlf1a.wav"), 1, ATTN_NORM, 0);
        CL_LogoutEffect(pl->current.origin, 0xe0);  // yellow
        break;

    case MZ_PISTOLA:
        VectorSet(dl->color, 1.0f, 0.6f, 0.23f);
        Q_snprintf(soundname, sizeof(soundname), "weapons/pistol/pistola%i.wav", (Q_rand() % 4) + 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 24.0f, 8.0f, -6.0f }, 8.0f);
        break;
    case MZ_PISTOLF:
        VectorSet(dl->color, 1.0f, 0.6f, 0.23f);
        Q_snprintf(soundname, sizeof(soundname), "weapons/pistol/pistolf%i.wav", (Q_rand() % 4) + 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 24.0f, 8.0f, -6.0f }, 8.0f);
        break;
    case MZ_SILENCER:
        VectorSet(dl->color, 0.5f, 0.5f, 0.5f);
        dl->radius = 100;
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/pistol/silencer.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_PIPE:
        VectorSet(dl->color, 0.5f, 0.5f, 0.5f);
        dl->radius = 60;
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/melee/swing.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_CROWBAR:
        VectorSet(dl->color, 0.5f, 0.5f, 0.7f);
        dl->radius = 60;
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/melee/swing.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_HMG:
        VectorSet(dl->color, 1.0f, 0.8f, 0.3f);
        dl->radius = 240 + (Q_rand() & 31);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/hmg/hmg.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_MACHN, (const vec3_t) { 30.0f, 9.0f, -8.0f }, 14.0f);
        break;
    case MZ_HMG_SIL:
        VectorSet(dl->color, 0.5f, 0.5f, 0.5f);
        dl->radius = 100;
        break;
    case MZ_PHALANX:
        VectorSet(dl->color, 1, 0.5f, 0.5f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/plasshot.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_PHALANX2:
        VectorSet(dl->color, 1, 0.5f, 0.5f);
        CL_AddWeaponMuzzleFX(MFLASH_ROCKET, (const vec3_t) { 18.0f, 10.0f, -6.0f }, 9.0f);
        break;
    case MZ_IONRIPPER:
        VectorSet(dl->color, 1, 0.5f, 0.5f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/rippfire.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_BOOMER, (const vec3_t) { 24.0f, 3.8f, -5.5f }, 15.0f);
        break;

    case MZ_PROX:
        VectorSet(dl->color, 1, 0.5f, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/grenlf1a.wav"), volume, ATTN_NORM, 0);
        S_StartSound(NULL, mz.entity, CHAN_AUTO,   S_RegisterSound("weapons/proxlr1a.wav"), volume, ATTN_NORM, 0.1f);
        CL_AddWeaponMuzzleFX(MFLASH_LAUNCH, (const vec3_t) { 18.0f, 6.0f, -6.5f }, 9.0f);
        break;
    case MZ_ETF_RIFLE:
        VectorSet(dl->color, 0.9f, 0.7f, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/nail1.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_ETF_RIFLE, (const vec3_t) { 24.0f, 5.25f, -5.5f }, 4.0f);
        break;
    case MZ_SHOTGUN2:
        // remaster overloads this as MZ_ETF_RIFLE_2
        if (cl.csr.extended) {
            VectorSet(dl->color, 0.9f, 0.7f, 0);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/nail1.wav"), volume, ATTN_NORM, 0);
            CL_AddWeaponMuzzleFX(MFLASH_ETF_RIFLE, (const vec3_t) { 24.0f, 4.0f, -5.5f }, 4.0f);
        } else {
            VectorSet(dl->color, 1, 1, 0);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/shotg2.wav"), volume, ATTN_NORM, 0);
        }
        break;
    case MZ_HEATBEAM:
        VectorSet(dl->color, 1, 1, 0);
        dl->die = cl.time + 100;
//      S_StartSound (NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/bfg__l1a.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_BEAMER, (const vec3_t) { 18.0f, 6.0f, -8.5f }, 16.0f);
        break;
    case MZ_BLASTER2:
        VectorSet(dl->color, 0, 1, 0);
        // FIXME - different sound for blaster2 ??
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/blastf1a.wav"), volume, ATTN_NORM, 0);
        break;
    case MZ_TRACKER:
        // negative flashes handled the same in gl/soft until CL_AddDLights
        VectorSet(dl->color, -1, -1, -1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/disint2.wav"), volume, ATTN_NORM, 0);
        CL_AddWeaponMuzzleFX(MFLASH_DIST, (const vec3_t) { 18.0f, 6.0f, -6.5f }, 10.0f);
        break;
    case MZ_NUKE1:
        VectorSet(dl->color, 1, 0, 0);
        dl->die = cl.time + 100;
        break;
    case MZ_NUKE2:
        VectorSet(dl->color, 1, 1, 0);
        dl->die = cl.time + 100;
        break;
    case MZ_NUKE4:
        VectorSet(dl->color, 0, 0, 1);
        dl->die = cl.time + 100;
        break;
    case MZ_NUKE8:
        VectorSet(dl->color, 0, 1, 1);
        dl->die = cl.time + 100;
        break;
    }

    if (cl_dlight_hacks->integer & DLHACK_NO_MUZZLEFLASH) {
        switch (mz.weapon) {
        case MZ_MACHINEGUN:
        case MZ_CHAINGUN1:
        case MZ_CHAINGUN2:
        case MZ_CHAINGUN3:
            memset(dl, 0, sizeof(*dl));
            break;
        }
    }
}


/*
==============
CL_MuzzleFlash2
==============
*/
void CL_MuzzleFlash2(void)
{
    centity_t   *ent;
    vec3_t      ofs, origin, flash_origin;
    cdlight_t   *dl;
    vec3_t      forward, right;
    char        soundname[MAX_QPATH];
    float       scale;

    // locate the origin
    ent = &cl_entities[mz.entity];
    AngleVectors(ent->current.angles, forward, right, NULL);

    scale = ent->current.scale;
    if (!scale)
        scale = 1.0f;

    VectorScale(monster_flash_offset[mz.weapon], scale, ofs);
    origin[0] = ent->current.origin[0] + forward[0] * ofs[0] + right[0] * ofs[1];
    origin[1] = ent->current.origin[1] + forward[1] * ofs[0] + right[1] * ofs[1];
    origin[2] = ent->current.origin[2] + forward[2] * ofs[0] + right[2] * ofs[1] + ofs[2];

    VectorMA(origin, 4.0f * scale, forward, flash_origin);

    dl = CL_AllocDlight(mz.entity);
    VectorCopy(origin,  dl->origin);
    dl->radius = 200 + (Q_rand() & 31);
    dl->die = cl.time + Cvar_ClampInteger(cl_muzzlelight_time, 0, 1000);

    switch (mz.weapon) {
    case MZ2_INFANTRY_MACHINEGUN_1:
    case MZ2_INFANTRY_MACHINEGUN_2:
    case MZ2_INFANTRY_MACHINEGUN_3:
    case MZ2_INFANTRY_MACHINEGUN_4:
    case MZ2_INFANTRY_MACHINEGUN_5:
    case MZ2_INFANTRY_MACHINEGUN_6:
    case MZ2_INFANTRY_MACHINEGUN_7:
    case MZ2_INFANTRY_MACHINEGUN_8:
    case MZ2_INFANTRY_MACHINEGUN_9:
    case MZ2_INFANTRY_MACHINEGUN_10:
    case MZ2_INFANTRY_MACHINEGUN_11:
    case MZ2_INFANTRY_MACHINEGUN_12:
    case MZ2_INFANTRY_MACHINEGUN_13:
    case MZ2_INFANTRY_MACHINEGUN_14:
    case MZ2_INFANTRY_MACHINEGUN_15:
    case MZ2_INFANTRY_MACHINEGUN_16:
    case MZ2_INFANTRY_MACHINEGUN_17:
    case MZ2_INFANTRY_MACHINEGUN_18:
    case MZ2_INFANTRY_MACHINEGUN_19:
    case MZ2_INFANTRY_MACHINEGUN_20:
    case MZ2_INFANTRY_MACHINEGUN_21:
    case MZ2_INFANTRY_MACHINEGUN_22:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("infantry/infatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 18.0f * scale);
        break;

    case MZ2_SOLDIER_MACHINEGUN_1:
    case MZ2_SOLDIER_MACHINEGUN_2:
    case MZ2_SOLDIER_MACHINEGUN_3:
    case MZ2_SOLDIER_MACHINEGUN_4:
    case MZ2_SOLDIER_MACHINEGUN_5:
    case MZ2_SOLDIER_MACHINEGUN_6:
    case MZ2_SOLDIER_MACHINEGUN_7:
    case MZ2_SOLDIER_MACHINEGUN_8:
    case MZ2_SOLDIER_MACHINEGUN_9:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("soldier/solatck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 13.0f * scale);
        break;

    case MZ2_GUNNER_MACHINEGUN_1:
    case MZ2_GUNNER_MACHINEGUN_2:
    case MZ2_GUNNER_MACHINEGUN_3:
    case MZ2_GUNNER_MACHINEGUN_4:
    case MZ2_GUNNER_MACHINEGUN_5:
    case MZ2_GUNNER_MACHINEGUN_6:
    case MZ2_GUNNER_MACHINEGUN_7:
    case MZ2_GUNNER_MACHINEGUN_8:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("gunner/gunatck2.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 24.0f * scale);
        break;

    case MZ2_ACTOR_MACHINEGUN_1:
    case MZ2_SUPERTANK_MACHINEGUN_1:
    case MZ2_SUPERTANK_MACHINEGUN_2:
    case MZ2_SUPERTANK_MACHINEGUN_3:
    case MZ2_SUPERTANK_MACHINEGUN_4:
    case MZ2_SUPERTANK_MACHINEGUN_5:
    case MZ2_SUPERTANK_MACHINEGUN_6:
    case MZ2_TURRET_MACHINEGUN:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("infantry/infatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 32.0f * scale);
        break;

    case MZ2_BOSS2_MACHINEGUN_L1:
    case MZ2_BOSS2_MACHINEGUN_L2:
    case MZ2_BOSS2_MACHINEGUN_L3:
    case MZ2_BOSS2_MACHINEGUN_L4:
    case MZ2_BOSS2_MACHINEGUN_L5:
    case MZ2_CARRIER_MACHINEGUN_L1:
    case MZ2_CARRIER_MACHINEGUN_L2:
        VectorSet(dl->color, 1, 1, 0);
        if (cl.csr.extended && mz.weapon == MZ2_BOSS2_MACHINEGUN_L2) {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("flyer/flyatck3.wav"), 1, ATTN_NONE, 0);
            CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 12.0f * scale);
        } else {
            CL_ParticleEffect(origin, vec3_origin, 0, 40);
            CL_SmokeAndFlash(origin);
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("infantry/infatck1.wav"), 1, ATTN_NONE, 0);
            CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 32.0f * scale);
        }
        break;

    case MZ2_SOLDIER_BLASTER_1:
    case MZ2_SOLDIER_BLASTER_2:
    case MZ2_SOLDIER_BLASTER_3:
    case MZ2_SOLDIER_BLASTER_4:
    case MZ2_SOLDIER_BLASTER_5:
    case MZ2_SOLDIER_BLASTER_6:
    case MZ2_SOLDIER_BLASTER_7:
    case MZ2_SOLDIER_BLASTER_8:
    case MZ2_SOLDIER_BLASTER_9:
    case MZ2_TURRET_BLASTER:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("soldier/solatck2.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 8.0f * scale);
        break;

    case MZ2_FLYER_BLASTER_1:
    case MZ2_FLYER_BLASTER_2:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("flyer/flyatck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 8.0f * scale);
        break;

    case MZ2_MEDIC_BLASTER_1:
    case MZ2_MEDIC_HYPERBLASTER1_1:
    case MZ2_MEDIC_HYPERBLASTER1_2:
    case MZ2_MEDIC_HYPERBLASTER1_3:
    case MZ2_MEDIC_HYPERBLASTER1_4:
    case MZ2_MEDIC_HYPERBLASTER1_5:
    case MZ2_MEDIC_HYPERBLASTER1_6:
    case MZ2_MEDIC_HYPERBLASTER1_7:
    case MZ2_MEDIC_HYPERBLASTER1_8:
    case MZ2_MEDIC_HYPERBLASTER1_9:
    case MZ2_MEDIC_HYPERBLASTER1_10:
    case MZ2_MEDIC_HYPERBLASTER1_11:
    case MZ2_MEDIC_HYPERBLASTER1_12:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("medic/medatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 8.0f * scale);
        break;

    case MZ2_HOVER_BLASTER_1:
    case MZ2_HOVER_BLASTER_2:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("hover/hovatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 8.0f * scale);
        break;

    case MZ2_FLOAT_BLASTER_1:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("floater/fltatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 8.0f * scale);
        break;

    case MZ2_SOLDIER_SHOTGUN_1:
    case MZ2_SOLDIER_SHOTGUN_2:
    case MZ2_SOLDIER_SHOTGUN_3:
    case MZ2_SOLDIER_SHOTGUN_4:
    case MZ2_SOLDIER_SHOTGUN_5:
    case MZ2_SOLDIER_SHOTGUN_6:
    case MZ2_SOLDIER_SHOTGUN_7:
    case MZ2_SOLDIER_SHOTGUN_8:
    case MZ2_SOLDIER_SHOTGUN_9:
        VectorSet(dl->color, 1, 1, 0);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("soldier/solatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_SHOTG, 0, 17.0f * scale);
        break;

    case MZ2_TANK_BLASTER_1:
    case MZ2_TANK_BLASTER_2:
    case MZ2_TANK_BLASTER_3:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("tank/tnkatck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 24.0f * scale);
        break;

    case MZ2_TANK_MACHINEGUN_1:
    case MZ2_TANK_MACHINEGUN_2:
    case MZ2_TANK_MACHINEGUN_3:
    case MZ2_TANK_MACHINEGUN_4:
    case MZ2_TANK_MACHINEGUN_5:
    case MZ2_TANK_MACHINEGUN_6:
    case MZ2_TANK_MACHINEGUN_7:
    case MZ2_TANK_MACHINEGUN_8:
    case MZ2_TANK_MACHINEGUN_9:
    case MZ2_TANK_MACHINEGUN_10:
    case MZ2_TANK_MACHINEGUN_11:
    case MZ2_TANK_MACHINEGUN_12:
    case MZ2_TANK_MACHINEGUN_13:
    case MZ2_TANK_MACHINEGUN_14:
    case MZ2_TANK_MACHINEGUN_15:
    case MZ2_TANK_MACHINEGUN_16:
    case MZ2_TANK_MACHINEGUN_17:
    case MZ2_TANK_MACHINEGUN_18:
    case MZ2_TANK_MACHINEGUN_19:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        Q_snprintf(soundname, sizeof(soundname), "tank/tnkatk2%c.wav", 'a' + Q_rand() % 5);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound(soundname), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 20.0f * scale);
        break;

    case MZ2_CHICK_ROCKET_1:
    case MZ2_TURRET_ROCKET:
        VectorSet(dl->color, 1, 0.5f, 0.2f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("chick/chkatck2.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_ROCKET, 0, 16.0f * scale);
        break;

    case MZ2_TANK_ROCKET_1:
    case MZ2_TANK_ROCKET_2:
    case MZ2_TANK_ROCKET_3:
        VectorSet(dl->color, 1, 0.5f, 0.2f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("tank/tnkatck1.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_ROCKET, 0, 28.0f * scale);
        break;

    case MZ2_SUPERTANK_ROCKET_1:
    case MZ2_SUPERTANK_ROCKET_2:
    case MZ2_SUPERTANK_ROCKET_3:
    case MZ2_BOSS2_ROCKET_1:
    case MZ2_BOSS2_ROCKET_2:
    case MZ2_BOSS2_ROCKET_3:
    case MZ2_BOSS2_ROCKET_4:
    case MZ2_CARRIER_ROCKET_1:
//  case MZ2_CARRIER_ROCKET_2:
//  case MZ2_CARRIER_ROCKET_3:
//  case MZ2_CARRIER_ROCKET_4:
        VectorSet(dl->color, 1, 0.5f, 0.2f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("tank/rocket.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_ROCKET, 0, 28.0f * scale);
        break;

    case MZ2_GUNNER_GRENADE_1:
    case MZ2_GUNNER_GRENADE_2:
    case MZ2_GUNNER_GRENADE_3:
    case MZ2_GUNNER_GRENADE_4:
    case MZ2_GUNNER_GRENADE2_1:
    case MZ2_GUNNER_GRENADE2_2:
    case MZ2_GUNNER_GRENADE2_3:
    case MZ2_GUNNER_GRENADE2_4:
    case MZ2_SUPERTANK_GRENADE_1:
    case MZ2_SUPERTANK_GRENADE_2:
        VectorSet(dl->color, 1, 0.5f, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("gunner/gunatck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_LAUNCH, 0, 18.0f * scale);
        break;

    case MZ2_GLADIATOR_RAILGUN_1:
    case MZ2_CARRIER_RAILGUN:
    case MZ2_WIDOW_RAIL:
    case MZ2_MAKRON_RAILGUN_1:
    case MZ2_ARACHNID_RAIL1:
    case MZ2_ARACHNID_RAIL2:
    case MZ2_ARACHNID_RAIL_UP1:
    case MZ2_ARACHNID_RAIL_UP2:
        VectorSet(dl->color, 0.5f, 0.5f, 1.0f);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_RAIL, 0, 32.0f * scale);
        break;

    case MZ2_MAKRON_BFG:
        VectorSet(dl->color, 0.5f, 1, 0.5f);
        //S_StartSound (NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("makron/bfg_fire.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BFG, 0, 64.0f * scale);
        break;

    case MZ2_MAKRON_BLASTER_1:
    case MZ2_MAKRON_BLASTER_2:
    case MZ2_MAKRON_BLASTER_3:
    case MZ2_MAKRON_BLASTER_4:
    case MZ2_MAKRON_BLASTER_5:
    case MZ2_MAKRON_BLASTER_6:
    case MZ2_MAKRON_BLASTER_7:
    case MZ2_MAKRON_BLASTER_8:
    case MZ2_MAKRON_BLASTER_9:
    case MZ2_MAKRON_BLASTER_10:
    case MZ2_MAKRON_BLASTER_11:
    case MZ2_MAKRON_BLASTER_12:
    case MZ2_MAKRON_BLASTER_13:
    case MZ2_MAKRON_BLASTER_14:
    case MZ2_MAKRON_BLASTER_15:
    case MZ2_MAKRON_BLASTER_16:
    case MZ2_MAKRON_BLASTER_17:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("makron/blaster.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 22.0f * scale);
        break;

    case MZ2_JORG_MACHINEGUN_L1:
    case MZ2_JORG_MACHINEGUN_L2:
    case MZ2_JORG_MACHINEGUN_L3:
    case MZ2_JORG_MACHINEGUN_L4:
    case MZ2_JORG_MACHINEGUN_L5:
    case MZ2_JORG_MACHINEGUN_L6:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("boss3/xfire.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 32.0f * scale);
        break;

    case MZ2_JORG_MACHINEGUN_R1:
    case MZ2_JORG_MACHINEGUN_R2:
    case MZ2_JORG_MACHINEGUN_R3:
    case MZ2_JORG_MACHINEGUN_R4:
    case MZ2_JORG_MACHINEGUN_R5:
    case MZ2_JORG_MACHINEGUN_R6:
        VectorSet(dl->color, 1, 1, 0);
        CL_ParticleEffect(origin, vec3_origin, 0, 40);
        CL_SmokeAndFlash(origin);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 32.0f * scale);
        break;

    case MZ2_JORG_BFG_1:
        VectorSet(dl->color, 0.5f, 1, 0.5f);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BFG, 0, 64.0f * scale);
        break;

    case MZ2_BOSS2_MACHINEGUN_R1:
    case MZ2_BOSS2_MACHINEGUN_R2:
    case MZ2_BOSS2_MACHINEGUN_R3:
    case MZ2_BOSS2_MACHINEGUN_R4:
    case MZ2_BOSS2_MACHINEGUN_R5:
    case MZ2_CARRIER_MACHINEGUN_R1:
    case MZ2_CARRIER_MACHINEGUN_R2:
        if (cl.csr.extended && mz.weapon == MZ2_BOSS2_MACHINEGUN_R2) {
            S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("flyer/flyatck3.wav"), 1, ATTN_NONE, 0);
            CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 12.0f * scale);
        } else {
            VectorSet(dl->color, 1, 1, 0);
            CL_ParticleEffect(origin, vec3_origin, 0, 40);
            CL_SmokeAndFlash(origin);
            CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_MACHN, 0, 32.0f * scale);
        }
        break;

    case MZ2_STALKER_BLASTER:
    case MZ2_DAEDALUS_BLASTER:
    case MZ2_DAEDALUS_BLASTER_2:
    case MZ2_MEDIC_BLASTER_2:
    case MZ2_WIDOW_BLASTER:
    case MZ2_WIDOW_BLASTER_SWEEP1:
    case MZ2_WIDOW_BLASTER_SWEEP2:
    case MZ2_WIDOW_BLASTER_SWEEP3:
    case MZ2_WIDOW_BLASTER_SWEEP4:
    case MZ2_WIDOW_BLASTER_SWEEP5:
    case MZ2_WIDOW_BLASTER_SWEEP6:
    case MZ2_WIDOW_BLASTER_SWEEP7:
    case MZ2_WIDOW_BLASTER_SWEEP8:
    case MZ2_WIDOW_BLASTER_SWEEP9:
    case MZ2_WIDOW_BLASTER_100:
    case MZ2_WIDOW_BLASTER_90:
    case MZ2_WIDOW_BLASTER_80:
    case MZ2_WIDOW_BLASTER_70:
    case MZ2_WIDOW_BLASTER_60:
    case MZ2_WIDOW_BLASTER_50:
    case MZ2_WIDOW_BLASTER_40:
    case MZ2_WIDOW_BLASTER_30:
    case MZ2_WIDOW_BLASTER_20:
    case MZ2_WIDOW_BLASTER_10:
    case MZ2_WIDOW_BLASTER_0:
    case MZ2_WIDOW_BLASTER_10L:
    case MZ2_WIDOW_BLASTER_20L:
    case MZ2_WIDOW_BLASTER_30L:
    case MZ2_WIDOW_BLASTER_40L:
    case MZ2_WIDOW_BLASTER_50L:
    case MZ2_WIDOW_BLASTER_60L:
    case MZ2_WIDOW_BLASTER_70L:
    case MZ2_WIDOW_RUN_1:
    case MZ2_WIDOW_RUN_2:
    case MZ2_WIDOW_RUN_3:
    case MZ2_WIDOW_RUN_4:
    case MZ2_WIDOW_RUN_5:
    case MZ2_WIDOW_RUN_6:
    case MZ2_WIDOW_RUN_7:
    case MZ2_WIDOW_RUN_8:
    case MZ2_MEDIC_HYPERBLASTER2_1:
    case MZ2_MEDIC_HYPERBLASTER2_2:
    case MZ2_MEDIC_HYPERBLASTER2_3:
    case MZ2_MEDIC_HYPERBLASTER2_4:
    case MZ2_MEDIC_HYPERBLASTER2_5:
    case MZ2_MEDIC_HYPERBLASTER2_6:
    case MZ2_MEDIC_HYPERBLASTER2_7:
    case MZ2_MEDIC_HYPERBLASTER2_8:
    case MZ2_MEDIC_HYPERBLASTER2_9:
    case MZ2_MEDIC_HYPERBLASTER2_10:
    case MZ2_MEDIC_HYPERBLASTER2_11:
    case MZ2_MEDIC_HYPERBLASTER2_12:
        VectorSet(dl->color, 0, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("tank/tnkatck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 2, 22.0f * scale);
        break;

    case MZ2_WIDOW_DISRUPTOR:
        VectorSet(dl->color, -1, -1, -1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/disint2.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_DIST, 0, 32.0f * scale);
        break;

    case MZ2_WIDOW_PLASMABEAM:
    case MZ2_WIDOW2_BEAMER_1:
    case MZ2_WIDOW2_BEAMER_2:
    case MZ2_WIDOW2_BEAMER_3:
    case MZ2_WIDOW2_BEAMER_4:
    case MZ2_WIDOW2_BEAMER_5:
    case MZ2_WIDOW2_BEAM_SWEEP_1:
    case MZ2_WIDOW2_BEAM_SWEEP_2:
    case MZ2_WIDOW2_BEAM_SWEEP_3:
    case MZ2_WIDOW2_BEAM_SWEEP_4:
    case MZ2_WIDOW2_BEAM_SWEEP_5:
    case MZ2_WIDOW2_BEAM_SWEEP_6:
    case MZ2_WIDOW2_BEAM_SWEEP_7:
    case MZ2_WIDOW2_BEAM_SWEEP_8:
    case MZ2_WIDOW2_BEAM_SWEEP_9:
    case MZ2_WIDOW2_BEAM_SWEEP_10:
    case MZ2_WIDOW2_BEAM_SWEEP_11:
        dl->radius = 300 + (Q_rand() & 100);
        VectorSet(dl->color, 1, 1, 0);
        dl->die = cl.time + 200;
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BEAMER, 0, 32.0f * scale);
        break;

    case MZ2_SOLDIER_RIPPER_1:
    case MZ2_SOLDIER_RIPPER_2:
    case MZ2_SOLDIER_RIPPER_3:
    case MZ2_SOLDIER_RIPPER_4:
    case MZ2_SOLDIER_RIPPER_5:
    case MZ2_SOLDIER_RIPPER_6:
    case MZ2_SOLDIER_RIPPER_7:
    case MZ2_SOLDIER_RIPPER_8:
    case MZ2_SOLDIER_RIPPER_9:
        VectorSet(dl->color, 1, 0.5f, 0.5f);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/rippfire.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BOOMER, 0, 32.0f * scale);
        break;

    case MZ2_SOLDIER_HYPERGUN_1:
    case MZ2_SOLDIER_HYPERGUN_2:
    case MZ2_SOLDIER_HYPERGUN_3:
    case MZ2_SOLDIER_HYPERGUN_4:
    case MZ2_SOLDIER_HYPERGUN_5:
    case MZ2_SOLDIER_HYPERGUN_6:
    case MZ2_SOLDIER_HYPERGUN_7:
    case MZ2_SOLDIER_HYPERGUN_8:
    case MZ2_SOLDIER_HYPERGUN_9:
        VectorSet(dl->color, 0, 0, 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/hyprbf1a.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 1, 8.0f * scale);
        break;

    case MZ2_GUARDIAN_BLASTER:
        VectorSet(dl->color, 1, 1, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("weapons/hyprbf1a.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_BLAST, 0, 16.0f * scale);
        break;

    case MZ2_GUNCMDR_CHAINGUN_1:
    case MZ2_GUNCMDR_CHAINGUN_2:
        VectorSet(dl->color, 0, 0, 1);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("guncmdr/gcdratck2.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_ETF_RIFLE, 0, 16.0f * scale);
        break;

    case MZ2_GUNCMDR_GRENADE_MORTAR_1:
    case MZ2_GUNCMDR_GRENADE_MORTAR_2:
    case MZ2_GUNCMDR_GRENADE_MORTAR_3:
    case MZ2_GUNCMDR_GRENADE_FRONT_1:
    case MZ2_GUNCMDR_GRENADE_FRONT_2:
    case MZ2_GUNCMDR_GRENADE_FRONT_3:
        VectorSet(dl->color, 1, 0.5f, 0);
        S_StartSound(NULL, mz.entity, CHAN_WEAPON, S_RegisterSound("guncmdr/gcdratck3.wav"), 1, ATTN_NORM, 0);
        CL_AddMuzzleFX(flash_origin, ent->current.angles, MFLASH_LAUNCH, 0, 18.0f * scale);
        break;
    }
}

/*
==============
CL_MuzzleFlash3
==============
*/
void CL_MuzzleFlash3(void)
{
    cdlight_t   *dl;
    centity_t   *pl;

    if (mz.entity < 1 || mz.entity >= cl.csr.max_edicts)
        return;

    pl = &cl_entities[mz.entity];

    dl = CL_AllocDlight(mz.entity);
    VectorCopy(pl->current.origin, dl->origin);
    dl->radius = 160 + (Q_rand() & 31);
    dl->die = cl.time + 60;
    VectorSet(dl->color, 1.0f, 1.0f, 1.0f);

    switch (mz.weapon) {
    case MZ3_LEADHIT_METAL:
    {
        char tinsnd[64];
        vec3_t up = { 0, 0, 1 };
        switch (Q_rand() % 4) {
        case 0:
            Q_strlcpy(tinsnd, "weapons/bullethit_tin.wav", sizeof(tinsnd));
            break;
        case 1:
            Q_strlcpy(tinsnd, "weapons/bullethit_tin2.wav", sizeof(tinsnd));
            break;
        case 2:
            Q_strlcpy(tinsnd, "weapons/bullethit_tin3.wav", sizeof(tinsnd));
            break;
        default:
            Q_snprintf(tinsnd, sizeof(tinsnd), "weapons/ric%d.wav", (Q_rand() % 3) + 1);
            break;
        }
        S_StartSound(NULL, mz.entity, CHAN_AUTO, S_RegisterSound(tinsnd), 1.0f, ATTN_NORM, 0.1f);
        CL_BulletImpactKP(pl->current.origin, up, TE_METAL_SPARKS);
        break;
    }
    default:
        break;
    }
}

/*
==============================================================

PARTICLE MANAGEMENT

==============================================================
*/

static cparticle_t  *active_particles, *free_particles;

static cparticle_t  particles[MAX_PARTICLES];

static void CL_ClearParticles(void)
{
    int     i;

    free_particles = &particles[0];
    active_particles = NULL;

    for (i = 0; i < MAX_PARTICLES - 1; i++)
        particles[i].next = &particles[i + 1];
    particles[i].next = NULL;
}

cparticle_t *CL_AllocParticle(void)
{
    cparticle_t *p;

    if (!free_particles)
        return NULL;
    p = free_particles;
    free_particles = p->next;
    p->next = active_particles;
    active_particles = p;

    p->scale = 1.0f;
    return p;
}

/*
===============
CL_ParticleEffect

Wall impact puffs
===============
*/
void CL_ParticleEffect(const vec3_t org, const vec3_t dir, int color, int count)
{
    int         i, j;
    cparticle_t *p;
    float       d;

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color + (Q_rand() & 7);

        d = Q_rand() & 31;
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() & 7) - 4) + d * dir[j];
            p->vel[j] = crand() * 20;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}


/*
===============
CL_ParticleEffect2
===============
*/
void CL_ParticleEffect2(const vec3_t org, const vec3_t dir, int color, int count)
{
    int         i, j;
    cparticle_t *p;
    float       d;

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color;

        d = Q_rand() & 7;
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() & 7) - 4) + d * dir[j];
            p->vel[j] = crand() * 20;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}


/*
===============
CL_TeleporterParticles
===============
*/
void CL_TeleporterParticles(const vec3_t org)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 8; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xdb;

        for (j = 0; j < 2; j++) {
            p->org[j] = org[j] - 16 + (Q_rand() & 31);
            p->vel[j] = crand() * 14;
        }

        p->org[2] = org[2] - 8 + (Q_rand() & 7);
        p->vel[2] = 80 + (Q_rand() & 7);

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -0.5f;
    }
}


/*
===============
CL_LogoutEffect

===============
*/
static void CL_LogoutEffect(const vec3_t org, int color)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 500; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;

        p->color = color + (Q_rand() & 7);

        p->org[0] = org[0] - 16 + frand() * 32;
        p->org[1] = org[1] - 16 + frand() * 32;
        p->org[2] = org[2] - 24 + frand() * 56;

        for (j = 0; j < 3; j++)
            p->vel[j] = crand() * 20;

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (1.0f + frand() * 0.3f);
    }
}


/*
===============
CL_ItemRespawnParticles

===============
*/
void CL_ItemRespawnParticles(const vec3_t org)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 64; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;

        p->color = 0xd4 + (Q_rand() & 3); // green

        p->org[0] = org[0] + crand() * 8;
        p->org[1] = org[1] + crand() * 8;
        p->org[2] = org[2] + crand() * 8;

        for (j = 0; j < 3; j++)
            p->vel[j] = crand() * 8;

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY * 0.2f;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (1.0f + frand() * 0.3f);
    }
}


/*
===============
CL_ExplosionParticles
===============
*/
void CL_ExplosionParticles(const vec3_t org)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 256; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xe0 + (Q_rand() & 7);

        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() % 32) - 16);
            p->vel[j] = (int)(Q_rand() % 384) - 192;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -0.8f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_BigTeleportParticles
===============
*/
void CL_BigTeleportParticles(const vec3_t org)
{
    static const byte   colortable[4] = {2 * 8, 13 * 8, 21 * 8, 18 * 8};
    int         i;
    cparticle_t *p;
    float       angle, dist;

    for (i = 0; i < 4096; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;

        p->color = colortable[Q_rand() & 3];

        angle = (Q_rand() & 1023) * (M_PIf * 2 / 1023);
        dist = Q_rand() & 31;
        p->org[0] = org[0] + cosf(angle) * dist;
        p->vel[0] = cosf(angle) * (70 + (Q_rand() & 63));
        p->accel[0] = -cosf(angle) * 100;

        p->org[1] = org[1] + sinf(angle) * dist;
        p->vel[1] = sinf(angle) * (70 + (Q_rand() & 63));
        p->accel[1] = -sinf(angle) * 100;

        p->org[2] = org[2] + 8 + (Q_rand() % 90);
        p->vel[2] = -100 + (int)(Q_rand() & 31);
        p->accel[2] = PARTICLE_GRAVITY * 4;
        p->alpha = 1.0f;

        p->alphavel = -0.3f / (0.5f + frand() * 0.3f);
    }
}


/*
===============
CL_BlasterParticles

Wall impact puffs
===============
*/
void CL_BlasterParticles(const vec3_t org, const vec3_t dir)
{
    int         i, j;
    cparticle_t *p;
    float       d;

    for (i = 0; i < 40; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xe0 + (Q_rand() & 7);

        d = Q_rand() & 15;
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() & 7) - 4) + d * dir[j];
            p->vel[j] = dir[j] * 30 + crand() * 40;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}


/*
===============
CL_BlasterTrail

===============
*/
void CL_BlasterTrail(centity_t *ent, const vec3_t end)
{
    vec3_t      move;
    vec3_t      vec;
    int         i, j, count;
    cparticle_t *p;
    const int   dec = 5;

    VectorSubtract(end, ent->lerp_origin, vec);
    count = VectorNormalize(vec) / dec;
    if (!count)
        return;

    VectorCopy(ent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.3f + frand() * 0.2f);
        p->color = 0xe0;
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand();
            p->vel[j] = crand() * 5;
        }

        VectorAdd(move, vec, move);
    }

    VectorCopy(move, ent->lerp_origin);
}

/*
===============
CL_FlagTrail

===============
*/
void CL_FlagTrail(centity_t *ent, const vec3_t end, int color)
{
    vec3_t      move;
    vec3_t      vec;
    int         i, j, count;
    cparticle_t *p;
    const int   dec = 5;

    VectorSubtract(end, ent->lerp_origin, vec);
    count = VectorNormalize(vec) / dec;
    if (!count)
        return;

    VectorCopy(ent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.8f + frand() * 0.2f);
        p->color = color;
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand() * 16;
            p->vel[j] = crand() * 5;
        }

        VectorAdd(move, vec, move);
    }

    VectorCopy(move, ent->lerp_origin);
}

/*
===============
CL_DiminishingTrail

Now combined with CL_RocketTrail().
===============
*/
void CL_DiminishingTrail(centity_t *ent, const vec3_t end, diminishing_trail_t type)
{
    static const byte  colors[DT_COUNT] = { 0xe8, 0xdb, 0x04, 0x04, 0xd8 };
    static const float alphas[DT_COUNT] = { 0.4f, 0.4f, 0.2f, 0.2f, 0.4f };
    vec3_t      move;
    vec3_t      vec;
    int         i, j, count;
    cparticle_t *p;
    const float dec = 0.5f;
    float       orgscale;
    float       velscale;

    VectorSubtract(end, ent->lerp_origin, vec);
    count = VectorNormalize(vec) / dec;
    if (!count)
        return;

    VectorCopy(ent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    if (ent->trailcount > 900) {
        orgscale = 4;
        velscale = 15;
    } else if (ent->trailcount > 800) {
        orgscale = 2;
        velscale = 10;
    } else {
        orgscale = 1;
        velscale = 5;
    }

    for (i = 0; i < count; i++) {
        // drop less particles as it flies
        if ((Q_rand() & 1023) < ent->trailcount) {
            p = CL_AllocParticle();
            if (!p)
                break;

            VectorClear(p->accel);
            p->time = cl.time;

            p->alpha = 1.0f;
            p->alphavel = -1.0f / (1 + frand() * alphas[type]);

            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + crand() * orgscale;
                p->vel[j] = crand() * velscale;
            }

            if (type >= DT_ROCKET)
                p->accel[2] = 20;
            else
                p->vel[2] -= PARTICLE_GRAVITY;

            if (type == DT_FIREBALL)
                p->color = colors[type] + (1024 - ent->trailcount) / 64;
            else
                p->color = colors[type] + (Q_rand() & 7);
        }

        // rocket fire (non-diminishing)
        if (type == DT_ROCKET && (Q_rand() & 15) == 0) {
            p = CL_AllocParticle();
            if (!p)
                break;

            VectorClear(p->accel);
            p->time = cl.time;

            p->alpha = 1.0f;
            p->alphavel = -1.0f / (1 + frand() * 0.2f);
            p->color = 0xdc + (Q_rand() & 3);
            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + crand() * 5;
                p->vel[j] = crand() * 20;
            }
            p->accel[2] = -PARTICLE_GRAVITY;
        }

        ent->trailcount -= 5;
        if (ent->trailcount < 100)
            ent->trailcount = 100;
        VectorAdd(move, vec, move);
    }

    VectorCopy(move, ent->lerp_origin);
}

/*
===============
CL_RailTrail

===============
*/
void CL_OldRailTrail(void)
{
    vec3_t      move;
    vec3_t      vec;
    float       len;
    int         j;
    cparticle_t *p;
    float       dec;
    vec3_t      right, up;
    int         i;
    float       d, c, s;
    vec3_t      dir;

    VectorCopy(te.pos1, move);
    VectorSubtract(te.pos2, te.pos1, vec);
    len = VectorNormalize(vec);

    MakeNormalVectors(vec, right, up);

    for (i = 0; i < len; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        VectorClear(p->accel);

        d = i * 0.1f;
        c = cosf(d);
        s = sinf(d);

        VectorScale(right, c, dir);
        VectorMA(dir, s, up, dir);

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (1 + frand() * 0.2f);
        p->color = 0x74 + (Q_rand() & 7);
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + dir[j] * 3;
            p->vel[j] = dir[j] * 6;
        }

        VectorAdd(move, vec, move);
    }

    dec = 0.75f;
    VectorScale(vec, dec, vec);
    VectorCopy(te.pos1, move);

    while (len > 0) {
        len -= dec;

        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        VectorClear(p->accel);

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.6f + frand() * 0.2f);
        p->color = Q_rand() & 15;

        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand() * 3;
            p->vel[j] = crand() * 3;
        }

        VectorAdd(move, vec, move);
    }
}


/*
===============
CL_BubbleTrail

===============
*/
void CL_BubbleTrail(const vec3_t start, const vec3_t end)
{
    vec3_t      move;
    vec3_t      vec;
    float       len;
    int         i, j;
    cparticle_t *p;
    float       dec;

    VectorCopy(start, move);
    VectorSubtract(end, start, vec);
    len = VectorNormalize(vec);

    dec = 32;
    VectorScale(vec, dec, vec);

    for (i = 0; i < len; i += dec) {
        p = CL_AllocParticle();
        if (!p)
            return;

        VectorClear(p->accel);
        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (1 + frand() * 0.2f);
        p->color = 4 + (Q_rand() & 7);
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand() * 2;
            p->vel[j] = crand() * 5;
        }
        p->vel[2] += 6;

        VectorAdd(move, vec, move);
    }
}


/*
===============
CL_FlyParticles
===============
*/

#define BEAMLENGTH  16

static void CL_FlyParticles(const vec3_t origin, int count)
{
    int         i;
    cparticle_t *p;
    float       angle;
    float       sp, sy, cp, cy;
    vec3_t      forward;
    float       dist;
    float       ltime;

    if (count > NUMVERTEXNORMALS)
        count = NUMVERTEXNORMALS;

    ltime = cl.time * 0.001f;
    for (i = 0; i < count; i += 2) {
        p = CL_AllocParticle();
        if (!p)
            return;

        angle = ltime * avelocities[i][0];
        sy = sinf(angle);
        cy = cosf(angle);
        angle = ltime * avelocities[i][1];
        sp = sinf(angle);
        cp = cosf(angle);

        forward[0] = cp * cy;
        forward[1] = cp * sy;
        forward[2] = -sp;

        p->time = cl.time;

        dist = sinf(ltime + i) * 64;
        p->org[0] = origin[0] + bytedirs[i][0] * dist + forward[0] * BEAMLENGTH;
        p->org[1] = origin[1] + bytedirs[i][1] * dist + forward[1] * BEAMLENGTH;
        p->org[2] = origin[2] + bytedirs[i][2] * dist + forward[2] * BEAMLENGTH;

        VectorClear(p->vel);
        VectorClear(p->accel);

        p->color = 0;

        p->alpha = 1;
        p->alphavel = INSTANT_PARTICLE;
    }
}

void CL_FlyEffect(centity_t *ent, const vec3_t origin)
{
    int     n;
    int     count;
    int     starttime;

    if (ent->fly_stoptime < cl.time) {
        starttime = cl.time;
        ent->fly_stoptime = cl.time + 60000;
    } else {
        starttime = ent->fly_stoptime - 60000;
    }

    n = cl.time - starttime;
    if (n < 20000)
        count = n * NUMVERTEXNORMALS / 20000;
    else {
        n = ent->fly_stoptime - cl.time;
        if (n < 20000)
            count = n * NUMVERTEXNORMALS / 20000;
        else
            count = NUMVERTEXNORMALS;
    }

    CL_FlyParticles(origin, count);
}


/*
===============
CL_BfgParticles
===============
*/
void CL_BfgParticles(const entity_t *ent)
{
    int         i;
    cparticle_t *p;
    float       angle;
    float       sp, sy, cp, cy;
    vec3_t      forward;
    float       dist;
    float       ltime;

    ltime = cl.time * 0.001f;
    for (i = 0; i < NUMVERTEXNORMALS; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        angle = ltime * avelocities[i][0];
        sy = sinf(angle);
        cy = cosf(angle);
        angle = ltime * avelocities[i][1];
        sp = sinf(angle);
        cp = cosf(angle);

        forward[0] = cp * cy;
        forward[1] = cp * sy;
        forward[2] = -sp;

        p->time = cl.time;

        dist = sinf(ltime + i) * 64;
        p->org[0] = ent->origin[0] + bytedirs[i][0] * dist + forward[0] * BEAMLENGTH;
        p->org[1] = ent->origin[1] + bytedirs[i][1] * dist + forward[1] * BEAMLENGTH;
        p->org[2] = ent->origin[2] + bytedirs[i][2] * dist + forward[2] * BEAMLENGTH;

        VectorClear(p->vel);
        VectorClear(p->accel);

        dist = Distance(p->org, ent->origin) / 90.0f;
        p->color = floorf(0xd0 + dist * 7);

        p->alpha = 1.0f - dist;
        p->alphavel = INSTANT_PARTICLE;
    }
}


/*
===============
CL_BFGExplosionParticles
===============
*/
//FIXME combined with CL_ExplosionParticles
void CL_BFGExplosionParticles(const vec3_t org)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 256; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xd0 + (Q_rand() & 7);

        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() % 32) - 16);
            p->vel[j] = (int)(Q_rand() % 384) - 192;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -0.8f / (0.5f + frand() * 0.3f);
    }
}


/*
===============
CL_TeleportParticles

===============
*/
void CL_TeleportParticles(const vec3_t org)
{
    int         i, j, k;
    cparticle_t *p;
    float       vel;
    vec3_t      dir;

    for (i = -16; i <= 16; i += 4)
        for (j = -16; j <= 16; j += 4)
            for (k = -16; k <= 32; k += 4) {
                p = CL_AllocParticle();
                if (!p)
                    return;

                p->time = cl.time;
                p->color = 7 + (Q_rand() & 7);

                p->alpha = 1.0f;
                p->alphavel = -1.0f / (0.3f + (Q_rand() & 7) * 0.02f);

                p->org[0] = org[0] + i + (Q_rand() & 3);
                p->org[1] = org[1] + j + (Q_rand() & 3);
                p->org[2] = org[2] + k + (Q_rand() & 3);

                dir[0] = j * 8;
                dir[1] = i * 8;
                dir[2] = k * 8;

                VectorNormalize(dir);
                vel = 50 + (Q_rand() & 63);
                VectorScale(dir, vel, p->vel);

                p->accel[0] = p->accel[1] = 0;
                p->accel[2] = -PARTICLE_GRAVITY;
            }
}

extern int          r_numparticles;
extern particle_t   r_particles[MAX_PARTICLES];

/*
===============
CL_AddParticles
===============
*/
void CL_AddParticles(void)
{
    cparticle_t     *p, *next;
    float           alpha;
    float           time, time2;
    cparticle_t     *active, *tail;
    particle_t      *part;

    active = NULL;
    tail = NULL;

    for (p = active_particles; p; p = next) {
        next = p->next;

        if (p->alphavel != INSTANT_PARTICLE) {
            time = (cl.time - p->time) * 0.001f;
            alpha = p->alpha + time * p->alphavel;
            if (alpha <= 0) {
                // faded out
                p->next = free_particles;
                free_particles = p;
                continue;
            }
        } else {
            time = 0.0f;
            alpha = p->alpha;
        }

        if (r_numparticles >= MAX_PARTICLES)
            break;
        part = &r_particles[r_numparticles++];

        p->next = NULL;
        if (!tail)
            active = tail = p;
        else {
            tail->next = p;
            tail = p;
        }

        time2 = time * time;

        part->origin[0] = p->org[0] + p->vel[0] * time + p->accel[0] * time2;
        part->origin[1] = p->org[1] + p->vel[1] * time + p->accel[1] * time2;
        part->origin[2] = p->org[2] + p->vel[2] * time + p->accel[2] * time2;

        part->rgba = p->rgba;
        part->color = p->color;
        part->alpha = min(alpha, 1.0f);
        part->scale = p->scale;

        if (p->alphavel == INSTANT_PARTICLE) {
            p->alphavel = 0.0f;
            p->alpha = 0.0f;
        }
    }

    active_particles = active;
}

/*
===============
CL_AddScreenShake
===============
*/
void CL_AddScreenShake(float intensity, int duration)
{
    if (duration <= 0 || intensity <= 0.0f)
        return;

    if (cl_screenshake && cl_screenshake->value <= 0.0f)
        return;

    if (cl.shake.intensity <= intensity || (cl.time - cl.shake.time) >= cl.shake.duration) {
        cl.shake.intensity = intensity;
        cl.shake.time = cl.time;
        cl.shake.duration = duration;
    }
}

/**
 * @brief Emits Kingpin bazooka rocket smoke and exhaust spark particle trails.
 *
 * Interpolates from the previous lerped projectile origin to `end` in discrete 2-unit
 * increments. Spawns rising buoyant smoke puffs with random grey shading and orange
 * combustion sparks subjected to gravity.
 *
 * @param cent Projectile client entity.
 * @param end Current projectile world position.
 */
void CL_RocketTrailKP(centity_t *cent, const vec3_t end)
{
    vec3_t move, vec;
    int count, i, j;
    cparticle_t *p;

    if (cl_img_explode1) {
        if (Distance(end, cl.refdef.vieworg) >= 64.0f) {
            vec3_t pos, dir;
            float len, step = 8.0f, falloff = 1.0f;

            VectorCopy(end, pos);
            VectorSubtract(cent->lerp_origin, end, dir);
            len = VectorNormalize(dir);

            if (len >= 8.0f) {
                while (len >= 8.0f) {
                    vec3_t vel;
                    float life, start_sz, end_sz;
                    int start_frame;

                    falloff -= step * (1.0f / 750.0f);
                    if (falloff <= 0.0f)
                        break;

                    life = falloff * (0.85f + frand() * 0.3f);
                    if (life <= 0.05f)
                        break;

                    step = 8.0f + (1.0f - life) * 24.0f;
                    start_sz = step;
                    end_sz = (life + 0.5f) * 32.0f;
                    start_frame = Q_clip((int)((1.0f - life) * 14.0f), 0, 13);

                    vel[0] = crand() * 5.0f;
                    vel[1] = crand() * 5.0f;
                    vel[2] = crand() * 5.0f;

                    CL_SpawnKpFxSprite(cl_img_explode1, RF_KP_ADDITIVE | RF_KP_SHEET_4X4,
                                       pos, vel, life, 1.0f, 0.0f,
                                       start_sz, end_sz, start_sz, end_sz,
                                       start_frame, 14);

                    VectorMA(pos, step, dir, pos);
                    len -= step;
                }
                VectorCopy(end, cent->lerp_origin);
            }
        } else {
            VectorCopy(end, cent->lerp_origin);
        }

        if (cl_img_corona_b) {
            trace_t tr;
            CL_Trace(&tr, cl.refdef.vieworg, end, vec3_origin, vec3_origin, MASK_SOLID);
            if (!tr.startsolid && !tr.allsolid && tr.fraction == 1.0f) {
                entity_t glow = { 0 };
                glow.skin = cl_img_corona_b;
                glow.flags = RF_KP_FX_SPRITE | RF_KP_ADDITIVE | RF_TRANSLUCENT;
                VectorCopy(end, glow.origin);
                glow.scale = 50.0f;
                glow.oldorigin[0] = 50.0f;
                glow.alpha = 1.0f;
                V_AddEntity(&glow);
            }
        }
        return;
    }

    const float dec = 2.0f;

    VectorSubtract(end, cent->lerp_origin, vec);
    count = (int)(VectorNormalize(vec) / dec);
    if (!count)
        return;

    VectorCopy(cent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    for (i = 0; i < count; i++) {
        // Smoke puff with thermal buoyancy
        if ((Q_rand() & 3) == 0) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            uint8_t c = 110 + (Q_rand() & 63);
            p->rgba.u32 = MakeColor(c, c, c, 180);
            p->scale = 1.4f + frand() * 1.2f;
            p->alpha = 0.75f;
            p->alphavel = -1.0f / (0.7f + frand() * 0.4f);
            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + crand() * 2.5f;
                p->vel[j] = crand() * 4.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = 25.0f; // rising buoyancy
        }

        // Exhaust spark falling under gravity
        if ((Q_rand() & 7) == 0) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(255, 140 + (Q_rand() & 95), 30, 255);
            p->scale = 0.9f + frand() * 0.4f;
            p->alpha = 1.0f;
            p->alphavel = -1.0f / (0.25f + frand() * 0.2f);
            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + crand() * 2.0f;
                p->vel[j] = crand() * 15.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = -PARTICLE_GRAVITY;
        }

        VectorAdd(move, vec, move);
    }

    VectorCopy(move, cent->lerp_origin);
}

/**
 * @brief Emits wispy smoke puffs behind Kingpin launched pipe grenades.
 *
 * Steps along the grenade trajectory vector in 4-unit intervals, spawning
 * expanding translucent smoke puffs with gentle vertical drift.
 *
 * @param cent Grenade client entity.
 * @param end Current projectile position.
 */
void CL_GrenadeTrailKP(centity_t *cent, const vec3_t end)
{
    vec3_t move, vec;
    int count, i, j;
    cparticle_t *p;

    if (cl_img_smoke_sm) {
        // Emit expanding alpha-blended smoke puffs along the flight path and
        // periodically while rolling/resting, rate-limited for high FPS.
        float dist = Distance(cent->lerp_origin, end);
        if (dist >= 16.0f || cl.time >= cent->fly_stoptime || cl.time < cent->fly_stoptime - 100) {
            if (!(Q_rand() & 1)) {
                CL_SpawnKpFxSprite(cl_img_smoke_sm, 0,
                                   end, vec3_origin, 0.4f,
                                   0.5f, 0.0f, 1.0f, 96.0f, 1.0f, 96.0f,
                                   0, 0);
            }
            cent->fly_stoptime = cl.time + 30;
            VectorCopy(end, cent->lerp_origin);
        }
        return;
    }

    const float dec = 4.0f;

    VectorSubtract(end, cent->lerp_origin, vec);
    count = (int)(VectorNormalize(vec) / dec);
    if (!count)
        return;

    VectorCopy(cent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    for (i = 0; i < count; i++) {
        if ((Q_rand() & 3) == 0) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            uint8_t c = 140 + (Q_rand() & 63);
            p->rgba.u32 = MakeColor(c, c, c, 140);
            p->scale = 0.9f + frand() * 0.7f;
            p->alpha = 0.6f;
            p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + crand() * 1.5f;
                p->vel[j] = crand() * 2.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = 18.0f; // gentle rising smoke
        }
        VectorAdd(move, vec, move);
    }

    VectorCopy(move, cent->lerp_origin);
}

/**
 * @brief Spawns high-impact Kingpin explosions for bazookas, grenades, and water blasts.
 *
 * Features:
 * - Distance-attenuated camera screen shake (radius 800 units).
 * - Dynamic lighting burst.
 * - Underwater explosions: blue dynamic light, "xpld_wat.wav", high-velocity rising water spout and foam bubbles.
 * - Air explosions: central fireball core, rising dark soot cloud, radial burning sparks, and outward shrapnel.
 *
 * @param org World origin of the blast center.
 * @param type Temporary entity blast type (e.g., TE_ROCKET_EXPLOSION, TE_GRENADE_EXPLOSION).
 */
void CL_ExplosionKP(const vec3_t org, const vec3_t dir, int count, int type)
{
    cdlight_t *dl;
    cparticle_t *p;
    vec3_t diff, normal;
    float dist;
    int i, j;
    bool has_dir = (dir && VectorLengthSquared(dir) > 0.01f);
    bool is_water = (type == TE_ROCKET_EXPLOSION_WATER ||
                     type == TE_GRENADE_EXPLOSION_WATER ||
                     type == TE_CONCUSSION_EXPLOSION_WATER);
    bool is_grenade = (type == TE_GRENADE_EXPLOSION ||
                       type == TE_CONCUSSION_EXPLOSION_BIG ||
                       type == TE_EXPLOSION2 ||
                       type == TE_EXPLOSION2_NL);
    bool is_rocket = (type == TE_ROCKET_EXPLOSION ||
                      type == TE_ROCKET_EXPLOSION_WATER);
    bool is_concussion = (type == TE_CONCUSSION_EXPLOSION ||
                          type == TE_CONCUSSION_EXPLOSION_WATER ||
                          type == TE_CONCUSSION_EXPLOSION_BIG);

    if (has_dir)
        VectorCopy(dir, normal);
    else
        VectorSet(normal, 0.0f, 0.0f, 1.0f);

    // Screen shake based on distance to player view (exclude rocket launcher impacts)
    if (!is_rocket) {
        VectorSubtract(org, cl.refdef.vieworg, diff);
        dist = VectorLength(diff);
        if (dist < 800.0f) {
            float factor = 1.0f - (dist / 800.0f);
            CL_AddScreenShake(factor * (is_water ? 5.0f : (is_grenade ? 7.0f : 9.5f)), is_water ? 250 : 400);
        }
    }

    if (is_water) {
        // Water explosion
        dl = CL_AllocDlight(0);
        VectorCopy(org, dl->origin);
        dl->radius = 280.0f;
        VectorSet(dl->color, 0.4f, 0.7f, 1.0f);
        dl->die = cl.time + 250;

        S_StartSound(org, 0, 0, S_RegisterSound("weapons/xpld_wat.wav"), 1, ATTN_NORM, 0);

        // Rising water spout / spray
        for (i = 0; i < 45; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(200, 225, 245, 210);
            p->scale = 1.5f + frand() * 1.5f;
            p->alpha = 0.9f;
            p->alphavel = -1.0f / (0.6f + frand() * 0.4f);
            for (j = 0; j < 3; j++) {
                p->org[j] = org[j] + crand() * 10.0f;
                p->vel[j] = crand() * 40.0f;
            }
            p->vel[2] = 80.0f + frand() * 120.0f;
            VectorClear(p->accel);
            p->accel[2] = -PARTICLE_GRAVITY * 1.5f;
        }

        // Bubbles / foam
        for (i = 0; i < 30; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(240, 245, 255, 180);
            p->scale = 0.8f + frand() * 0.6f;
            p->alpha = 0.8f;
            p->alphavel = -1.0f / (0.8f + frand() * 0.5f);
            for (j = 0; j < 3; j++) {
                p->org[j] = org[j] + crand() * 15.0f;
                p->vel[j] = crand() * 20.0f;
            }
            p->vel[2] = 30.0f + frand() * 40.0f;
            VectorClear(p->accel);
            p->accel[2] = 10.0f;
        }
        return;
    }

    // Dynamic light
    dl = CL_AllocDlight(0);
    VectorCopy(org, dl->origin);
    dl->radius = is_grenade ? 300.0f : 340.0f;
    VectorSet(dl->color, 1.0f, 0.78f, 0.45f);
    dl->die = cl.time + (is_grenade ? 260 : 340);

    // Play explosion sound
    const char *sound_path = is_grenade ? "world/explosion2.wav" : "world/explosion1.wav";
    S_StartSound(org, 0, 0, S_RegisterSound(sound_path), 1, ATTN_NORM, 0);

    // 1. Overlapping animated 4x4 Kingpin fireball sprites
    bool has_fireball_sprites = (cl_img_explode1 != 0 || cl_img_explode2 != 0);
    if (has_fireball_sprites) {
        vec3_t blast_pos, drift;
        int clamped_cnt = Q_clip(count > 0 ? count : 15, 1, 30);
        float size_scale = 1.0f + ((float)clamped_cnt / 30.0f);
        float rnd_scale = 1.5f + frand();
        float start_w, end_w, start_h, end_h;

        if (type == TE_CONCUSSION_EXPLOSION_BIG || type == TE_EXPLOSION1_BIG)
            size_scale *= 1.25f;

        VectorMA(org, has_dir ? 28.0f : 12.0f, normal, blast_pos);
        VectorScale(normal, (1.5f - normal[2]) * size_scale * 12.8f, drift);

        start_w = rnd_scale * 40.0f;
        end_w   = rnd_scale * 60.0f * size_scale;
        start_h = rnd_scale * 48.0f;
        end_h   = rnd_scale * 72.0f * size_scale;

        if (cl_img_explode2) {
            CL_SpawnKpFxSprite(cl_img_explode2, RF_KP_ADDITIVE | RF_KP_SHEET_4X4,
                               blast_pos, drift, 0.7f + frand() * 0.25f,
                               1.0f, 0.85f, start_w, end_w, start_h, end_h, 0, 16);
        }
        if (cl_img_explode1) {
            CL_SpawnKpFxSprite(cl_img_explode1, RF_KP_ADDITIVE | RF_KP_SHEET_4X4,
                               blast_pos, drift, 1.0f + frand() * 0.25f,
                               1.0f, 0.85f, start_w, end_w, start_h, end_h, 0, 14);
        }

        // Concussion blast bright corona flash
        if (is_concussion && cl_img_corona_b) {
            vec3_t flash_pos;
            VectorMA(org, 16.0f, normal, flash_pos);
            if (Distance(cl.refdef.vieworg, flash_pos) > 128.0f) {
                trace_t tr;
                CL_Trace(&tr, cl.refdef.vieworg, flash_pos, vec3_origin, vec3_origin, MASK_SOLID);
                if (!tr.startsolid && tr.fraction == 1.0f) {
                    CL_SpawnKpFxSprite(cl_img_corona_b, RF_KP_ADDITIVE,
                                       flash_pos, vec3_origin, 0.3f,
                                       1.0f, 0.0f, 200.0f, 500.0f, 200.0f, 500.0f, 0, 0);
                }
            }
        }
    } else {
        // Particle fireball fallback if sprite assets are unavailable
        int fire_count = is_grenade ? 18 : 28;
        for (i = 0; i < fire_count; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(255, 150 + (Q_rand() & 80), 20, 255);
            p->scale = 2.4f + frand() * (is_grenade ? 1.4f : 2.2f);
            p->alpha = 1.0f;
            p->alphavel = -1.0f / (0.35f + frand() * 0.25f);
            for (j = 0; j < 3; j++) {
                p->org[j] = org[j] + crand() * 6.0f;
                p->vel[j] = crand() * (is_grenade ? 55.0f : 75.0f);
            }
            VectorClear(p->accel);
            p->accel[2] = 10.0f;
        }
    }

    // 2. Rising dark smoke cloud
    int smoke_count = has_fireball_sprites ? 14 : (is_grenade ? 24 : 36);
    for (i = 0; i < smoke_count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        uint8_t c = 40 + (Q_rand() & 40);
        p->rgba.u32 = MakeColor(c, c, c, 200);
        p->scale = 2.2f + frand() * 2.0f;
        p->alpha = 0.75f;
        p->alphavel = -1.0f / (0.9f + frand() * 0.5f);
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + crand() * 14.0f;
            p->vel[j] = crand() * 28.0f;
        }
        p->vel[2] = 20.0f + frand() * 30.0f;
        VectorClear(p->accel);
        p->accel[2] = 30.0f; // thermal rise
    }

    // 3. High-speed directional sparks
    int spark_count = is_grenade ? 28 : 42;
    float spark_speed = is_grenade ? 180.0f : 240.0f;
    for (i = 0; i < spark_count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(255, 195 + (Q_rand() & 60), 45, 255);
        p->scale = 1.1f + frand() * 0.5f;
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.5f + frand() * 0.45f);
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + normal[j] * 5.0f + crand() * 4.0f;
            p->vel[j] = (has_dir ? (normal[j] * 0.65f + crand()) : crand()) * spark_speed;
        }
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 1.8f;
    }

    // 4. Shrapnel / debris chunks
    int debris_count = is_grenade ? 14 : 12;
    for (i = 0; i < debris_count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(70, 65, 60, 255);
        p->scale = 1.4f + frand() * 0.7f;
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.8f + frand() * 0.4f);
        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + crand() * 8.0f;
            p->vel[j] = (has_dir ? (normal[j] * 0.5f + crand()) : crand()) * 130.0f;
        }
        p->vel[2] += 40.0f + frand() * 90.0f;
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 2.0f;
    }
}

void CL_RocketExplosionKP(const vec3_t org)
{
    CL_ExplosionKP(org, vec3_origin, 20, TE_ROCKET_EXPLOSION);
}

/**
 * @brief Spawns Kingpin ambient fire particles (e.g. for light_fire_sm/med/lg, fire barrels, torches).
 *
 * @param org Center position of fire.
 * @param count Size / intensity indicator from server (e.g. 16, 24, 32).
 * @param speed Optional vertical drift speed.
 */
void CL_FireKP(const vec3_t org, int count, int speed)
{
    cparticle_t *p;
    int num_particles;
    int i, j;
    float radius;

    if (count <= 0)
        count = 16;

    radius = (float)count * 0.4f;
    num_particles = count / 3;
    if (num_particles < 4)
        num_particles = 4;
    else if (num_particles > 16)
        num_particles = 16;

    for (i = 0; i < num_particles; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        // Warm flickering flame color (yellow-orange core to deep orange)
        if (i & 1)
            p->rgba.u32 = MakeColor(255, 190 + (Q_rand() & 60), 30 + (Q_rand() & 30), 230);
        else
            p->rgba.u32 = MakeColor(255, 110 + (Q_rand() & 70), 10, 210);

        p->scale = 1.0f + frand() * 0.8f + (float)count * 0.03f;
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.28f + frand() * 0.18f);

        for (j = 0; j < 2; j++) {
            p->org[j] = org[j] + crand() * radius;
            p->vel[j] = crand() * 8.0f;
        }
        p->org[2] = org[2] + frand() * 4.0f;
        p->vel[2] = (speed > 0 ? (float)speed * 3.5f : 35.0f) + frand() * 25.0f;

        VectorClear(p->accel);
        p->accel[2] = 20.0f;
    }

    // Subtle dynamic light glow for the flame
    cdlight_t *dl = CL_AllocDlight(0);
    VectorCopy(org, dl->origin);
    dl->radius = (float)count * 5.0f + (Q_rand() & 15);
    VectorSet(dl->color, 1.0f, 0.55f, 0.15f);
    dl->die = cl.time + 120;
}

/**
 * @brief Spawns Kingpin ambient smoke particles (e.g. rising from fire barrels or chimneys).
 *
 * @param org Position of smoke emitter.
 * @param count Smoke density / size.
 * @param speed Optional drift speed.
 */
void CL_SmokeKP(const vec3_t org, int count, int speed)
{
    cparticle_t *p;
    int num_particles;
    int i, j;
    float radius;

    if (count <= 0)
        count = 16;

    radius = (float)count * 0.4f;
    num_particles = count / 5;
    if (num_particles < 2)
        num_particles = 2;
    else if (num_particles > 10)
        num_particles = 10;

    for (i = 0; i < num_particles; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        uint8_t c = 45 + (Q_rand() & 35);
        p->rgba.u32 = MakeColor(c, c, c, 175);
        p->scale = 1.6f + frand() * 1.2f + (float)count * 0.04f;
        p->alpha = 0.75f;
        p->alphavel = -1.0f / (0.75f + frand() * 0.45f);

        for (j = 0; j < 2; j++) {
            p->org[j] = org[j] + crand() * radius;
            p->vel[j] = crand() * 6.0f;
        }
        p->org[2] = org[2] + (float)count * 0.4f + frand() * 6.0f;
        p->vel[2] = (speed > 0 ? (float)speed * 2.5f : 25.0f) + frand() * 20.0f;

        VectorClear(p->accel);
        p->accel[2] = 12.0f;
    }
}

/**
 * @brief Spawns Kingpin steam vent particles.
 *
 * @param org Position of steam nozzle.
 * @param dir Direction steam is shooting.
 * @param count Density.
 */
void CL_SteamKP(const vec3_t org, const vec3_t dir, int count)
{
    cparticle_t *p;
    int num_particles;
    int i, j;
    vec3_t d;

    if (VectorLength(dir) < 0.1f)
        VectorSet(d, 0, 0, 1.0f);
    else {
        VectorCopy(dir, d);
        VectorNormalize(d);
    }

    num_particles = count / 4;
    if (num_particles < 3)
        num_particles = 3;
    else if (num_particles > 12)
        num_particles = 12;

    for (i = 0; i < num_particles; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(210, 215, 225, 140);
        p->scale = 1.4f + frand() * 1.0f;
        p->alpha = 0.65f;
        p->alphavel = -1.0f / (0.45f + frand() * 0.25f);

        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + crand() * 2.0f;
            p->vel[j] = d[j] * (60.0f + frand() * 40.0f) + crand() * 15.0f;
        }
        VectorClear(p->accel);
        p->accel[2] = 15.0f;
    }
}

/**
 * @brief Spawns visceral directional blood splatters and fine red mist for gunshot impacts.
 *
 * Spawns fast crimson droplets oriented along the surface exit/impact normal vector `dir`
 * with heavy gravity deceleration, accompanied by expanding fine red mist puffs.
 *
 * @param pos World position of flesh impact.
 * @param dir Normal vector of bullet trajectory or impact surface.
 */
void CL_BloodSpurtKP(const vec3_t pos, const vec3_t dir)
{
    cparticle_t *p;
    vec3_t d;
    int i, j;

    if (VectorLength(dir) < 0.1f) {
        VectorSet(d, 0, 0, 1.0f);
    } else {
        VectorCopy(dir, d);
        VectorNormalize(d);
    }

    // Droplets
    for (i = 0; i < 35; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        uint8_t red = 140 + (Q_rand() & 85);
        p->rgba.u32 = MakeColor(red, 5 + (Q_rand() & 15), 5 + (Q_rand() & 15), 240);
        p->scale = 1.0f + frand() * 0.8f;
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.5f + frand() * 0.4f);
        for (j = 0; j < 3; j++) {
            p->org[j] = pos[j] + crand() * 2.0f;
            p->vel[j] = d[j] * (35.0f + frand() * 55.0f) + crand() * 25.0f;
        }
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 2.0f;
    }

    // Fine mist
    for (i = 0; i < 12; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(120, 0, 0, 170);
        p->scale = 2.0f + frand() * 1.5f;
        p->alpha = 0.7f;
        p->alphavel = -1.0f / (0.35f + frand() * 0.25f);
        for (j = 0; j < 3; j++) {
            p->org[j] = pos[j] + crand() * 3.0f;
            p->vel[j] = d[j] * 15.0f + crand() * 12.0f;
        }
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 0.5f;
    }
}

/**
 * @brief Produces surface-dependent bullet impact audio and visual particle effects.
 *
 * Traces into the world geometry at `pos` along `dir` to identify the BSP surface material:
 * - Metal / Tin: Plays "weapons/bullethit_tin*.wav", dynamic flash light, fast bouncing sparks.
 * - Wood / Crate: Plays ricochet SFX, wood splinter debris particles, and sawdust puffs.
 * - Water: Plays "weapons/xpld_wat.wav", water droplets, and foam spray.
 * - Concrete / Brick / Stone: Plays ricochet SFX, masonry dust clouds, and small chipped pebbles.
 *
 * @param pos World origin of impact.
 * @param dir Surface outward normal vector.
 * @param type Temporary entity impact type (e.g. TE_METAL_SPARKS, TE_GUNSHOT, TE_SHOTGUN).
 */
extern mtexinfo_t nulltexinfo;

void CL_BulletImpactKP(const vec3_t pos, const vec3_t dir, int type)
{
    vec3_t d, start, end;
    trace_t tr;
    int surf_flags = 0;
    const char *texname = "";
    cparticle_t *p;
    int i, j;

    if (VectorLength(dir) < 0.1f) {
        VectorSet(d, 0, 0, 1.0f);
    } else {
        VectorCopy(dir, d);
        VectorNormalize(d);
    }

    // Trace back along normal into surface to identify material
    VectorMA(pos, 2.0f, d, start);
    VectorMA(pos, -4.0f, d, end);
    CL_Trace(&tr, start, end, vec3_origin, vec3_origin, MASK_SOLID | MASK_WATER);

    if (tr.surface && tr.surface != &(nulltexinfo.c)) {
        surf_flags = tr.surface->flags;
        texname = tr.surface->name;
    }

    bool is_water = (surf_flags & SURF_WATER) || (tr.contents & MASK_WATER) ||
                    (strstr(texname, "water") != NULL);
    bool is_metal = (type == TE_METAL_SPARKS) ||
                    (surf_flags & (SURF_METAL | SURF_METAL_L)) ||
                    (strstr(texname, "metal") != NULL) ||
                    (strstr(texname, "iron") != NULL) ||
                    (strstr(texname, "tin") != NULL) ||
                    (strstr(texname, "grate") != NULL) ||
                    (strstr(texname, "steel") != NULL);
    bool is_wood = (surf_flags & SURF_WOOD) ||
                   (strstr(texname, "wood") != NULL) ||
                   (strstr(texname, "crate") != NULL) ||
                   (strstr(texname, "plank") != NULL) ||
                   (strstr(texname, "board") != NULL);

    if (is_water) {
        // Water splash
        S_StartSound(pos, 0, 0, S_RegisterSound("weapons/xpld_wat.wav"), 1, ATTN_NORM, 0);
        for (i = 0; i < 24; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(180, 210, 240, 200);
            p->scale = 1.2f + frand() * 0.8f;
            p->alpha = 0.9f;
            p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
            for (j = 0; j < 3; j++) {
                p->org[j] = pos[j] + crand() * 2.0f;
                p->vel[j] = d[j] * 50.0f + crand() * 25.0f;
            }
            p->vel[2] += 30.0f;
            VectorClear(p->accel);
            p->accel[2] = -PARTICLE_GRAVITY * 2.0f;
        }
        return;
    }

    if (is_metal) {
        // Metal impact: tin sound + bright bouncing sparks + small flash dlight
        static const char *const tin_sounds[] = {
            "weapons/bullethit_tin.wav",
            "weapons/bullethit_tin2.wav",
            "weapons/bullethit_tin3.wav"
        };
        int s = Q_rand() % 3;
        S_StartSound(pos, 0, 0, S_RegisterSound(tin_sounds[s]), 1, ATTN_NORM, 0);

        // Flash dlight
        cdlight_t *dl = CL_AllocDlight(0);
        VectorCopy(pos, dl->origin);
        dl->radius = 60.0f;
        VectorSet(dl->color, 1.0f, 0.9f, 0.5f);
        dl->die = cl.time + 40;

        // Bright bouncing sparks
        for (i = 0; i < 25; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(255, 210 + (Q_rand() & 45), 80 + (Q_rand() & 120), 255);
            p->scale = 0.9f + frand() * 0.5f;
            p->alpha = 1.0f;
            p->alphavel = -1.0f / (0.35f + frand() * 0.25f);
            for (j = 0; j < 3; j++) {
                p->org[j] = pos[j] + crand() * 1.5f;
                p->vel[j] = d[j] * (90.0f + frand() * 110.0f) + crand() * 70.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = -PARTICLE_GRAVITY * 2.0f;
        }

        // Wispy smoke
        for (i = 0; i < 4; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(160, 160, 160, 140);
            p->scale = 1.5f + frand() * 0.8f;
            p->alpha = 0.6f;
            p->alphavel = -1.0f / (0.4f + frand() * 0.2f);
            for (j = 0; j < 3; j++) {
                p->org[j] = pos[j] + crand() * 2.0f;
                p->vel[j] = d[j] * 12.0f + crand() * 8.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = 15.0f;
        }
        return;
    }

    if (is_wood) {
        // Wood impact: splinters & chips + sawdust
        int r = Q_rand() & 7;
        if (r == 1)
            S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric1.wav"), 1, ATTN_NORM, 0);
        else if (r == 2)
            S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric2.wav"), 1, ATTN_NORM, 0);
        else if (r == 3)
            S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric3.wav"), 1, ATTN_NORM, 0);

        // Splinters
        for (i = 0; i < 18; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(160 + (Q_rand() & 40), 105 + (Q_rand() & 30), 55 + (Q_rand() & 20), 255);
            p->scale = 1.2f + frand() * 0.7f;
            p->alpha = 1.0f;
            p->alphavel = -1.0f / (0.55f + frand() * 0.35f);
            for (j = 0; j < 3; j++) {
                p->org[j] = pos[j] + crand() * 1.5f;
                p->vel[j] = d[j] * (50.0f + frand() * 70.0f) + crand() * 35.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = -PARTICLE_GRAVITY * 1.8f;
        }

        // Sawdust puff
        for (i = 0; i < 7; i++) {
            p = CL_AllocParticle();
            if (!p)
                break;
            p->time = cl.time;
            p->color = -1;
            p->rgba.u32 = MakeColor(190, 160, 115, 160);
            p->scale = 1.6f + frand() * 1.0f;
            p->alpha = 0.65f;
            p->alphavel = -1.0f / (0.45f + frand() * 0.25f);
            for (j = 0; j < 3; j++) {
                p->org[j] = pos[j] + crand() * 2.0f;
                p->vel[j] = d[j] * 18.0f + crand() * 12.0f;
            }
            VectorClear(p->accel);
            p->accel[2] = 10.0f;
        }
        return;
    }

    // Default: Concrete, stone, brick, plaster
    int r = Q_rand() & 7;
    if (r == 1)
        S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric1.wav"), 1, ATTN_NORM, 0);
    else if (r == 2)
        S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric2.wav"), 1, ATTN_NORM, 0);
    else if (r == 3)
        S_StartSound(pos, 0, 0, S_RegisterSound("weapons/ric3.wav"), 1, ATTN_NORM, 0);

    // Dust puffs
    for (i = 0; i < 20; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        uint8_t c = 170 + (Q_rand() & 40);
        p->rgba.u32 = MakeColor(c, c, c - 5, 180);
        p->scale = 1.6f + frand() * 1.2f;
        p->alpha = 0.75f;
        p->alphavel = -1.0f / (0.45f + frand() * 0.3f);
        for (j = 0; j < 3; j++) {
            p->org[j] = pos[j] + crand() * 2.0f;
            p->vel[j] = d[j] * (25.0f + frand() * 45.0f) + crand() * 20.0f;
        }
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 0.6f;
    }

    // Small stone debris/pebbles
    for (i = 0; i < 8; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(120, 115, 110, 255);
        p->scale = 1.0f + frand() * 0.5f;
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
        for (j = 0; j < 3; j++) {
            p->org[j] = pos[j] + crand() * 1.0f;
            p->vel[j] = d[j] * (70.0f + frand() * 50.0f) + crand() * 40.0f;
        }
        VectorClear(p->accel);
        p->accel[2] = -PARTICLE_GRAVITY * 2.0f;
    }
}



/*
==============
CL_ClearEffects

==============
*/
void CL_ClearEffects(void)
{
    CL_ClearLightStyles();
    CL_ClearParticles();
    CL_ClearDlights();
}

void CL_InitEffects(void)
{
    int i, j;

    for (i = 0; i < NUMVERTEXNORMALS; i++)
        for (j = 0; j < 3; j++)
            avelocities[i][j] = (Q_rand() & 255) * 0.01f;

    cl_lerp_lightstyles = Cvar_Get("cl_lerp_lightstyles", "0", 0);
    cl_muzzlelight_time = Cvar_Get("cl_muzzlelight_time", "16", 0);
}
