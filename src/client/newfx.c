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
// cl_newfx.c -- MORE entity effects parsing and management

#include "client.h"

void CL_Flashlight(int ent, const vec3_t pos)
{
    cdlight_t   *dl;

    dl = CL_AllocDlight(ent);
    VectorCopy(pos, dl->origin);
    dl->radius = 400;
    dl->die = cl.time + 100;
    VectorSet(dl->color, 1, 1, 1);
}

/*
======
CL_ColorFlash - flash of light
======
*/
void CL_ColorFlash(const vec3_t pos, int ent, int intensity, float r, float g, float b)
{
    cdlight_t   *dl;

    dl = CL_AllocDlight(ent);
    VectorCopy(pos, dl->origin);
    dl->radius = intensity;
    dl->die = cl.time + 100;
    VectorSet(dl->color, r, g, b);
}

/*
======
CL_DebugTrail
======
*/
void CL_DebugTrail(const vec3_t start, const vec3_t end)
{
    vec3_t      move;
    vec3_t      vec;
    float       len;
    cparticle_t *p;
    float       dec;

    VectorCopy(start, move);
    VectorSubtract(end, start, vec);
    len = VectorNormalize(vec);

    dec = 3;
    VectorScale(vec, dec, vec);
    VectorCopy(start, move);

    while (len > 0) {
        len -= dec;

        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        VectorClear(p->accel);
        VectorClear(p->vel);
        p->alpha = 1.0f;
        p->alphavel = -0.1f;
        p->color = 0x74 + (Q_rand() & 7);
        VectorCopy(move, p->org);
        VectorAdd(move, vec, move);
    }
}

void CL_ForceWall(const vec3_t start, const vec3_t end, int color)
{
    vec3_t      move;
    vec3_t      vec;
    float       len;
    int         j;
    cparticle_t *p;

    VectorCopy(start, move);
    VectorSubtract(end, start, vec);
    len = VectorNormalize(vec);

    VectorScale(vec, 4, vec);

    // FIXME: this is a really silly way to have a loop
    while (len > 0) {
        len -= 4;

        if (frand() > 0.3f) {
            p = CL_AllocParticle();
            if (!p)
                return;
            VectorClear(p->accel);

            p->time = cl.time;

            p->alpha = 1.0f;
            p->alphavel =  -1.0f / (3.0f + frand() * 0.5f);
            p->color = color;
            for (j = 0; j < 3; j++)
                p->org[j] = move[j] + crand() * 3;
            p->vel[0] = 0;
            p->vel[1] = 0;
            p->vel[2] = -40 - (crand() * 10);
        }

        VectorAdd(move, vec, move);
    }
}


/*
===============
CL_BubbleTrail2 (lets you control the # of bubbles by setting the distance between the spawns)

===============
*/
void CL_BubbleTrail2(const vec3_t start, const vec3_t end, int dist)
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

    dec = dist;
    VectorScale(vec, dec, vec);

    for (i = 0; i < len; i += dec) {
        p = CL_AllocParticle();
        if (!p)
            return;

        VectorClear(p->accel);
        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (1 + frand() * 0.1f);
        p->color = 4 + (Q_rand() & 7);
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand() * 2;
            p->vel[j] = crand() * 10;
        }
        p->org[2] -= 4;
        p->vel[2] += 20;

        VectorAdd(move, vec, move);
    }
}

void CL_Heatbeam(const vec3_t start, const vec3_t forward)
{
    vec3_t      move;
    vec3_t      vec;
    float       len;
    int         j;
    cparticle_t *p;
    int         i;
    float       c, s;
    vec3_t      dir;
    float       ltime;
    float       step = 32.0f, rstep;
    float       start_pt;
    float       rot;
    float       variance;

    VectorCopy(start, move);
    len = VectorNormalize2(forward, vec);

    ltime = cl.time * 0.001f;
    start_pt = fmodf(ltime * 96.0f, step);
    VectorMA(move, start_pt, vec, move);

    VectorScale(vec, step, vec);

    rstep = M_PIf / 10.0f;
    for (i = start_pt; i < len; i += step) {
        for (rot = 0; rot < M_PIf * 2; rot += rstep) {
            p = CL_AllocParticle();
            if (!p)
                return;

            p->time = cl.time;
            VectorClear(p->accel);
            variance = 0.5f;
            c = cosf(rot) * variance;
            s = sinf(rot) * variance;

            // trim it so it looks like it's starting at the origin
            if (i < 10) {
                VectorScale(cl.v_right, c * (i / 10.0f), dir);
                VectorMA(dir, s * (i / 10.0f), cl.v_up, dir);
            } else {
                VectorScale(cl.v_right, c, dir);
                VectorMA(dir, s, cl.v_up, dir);
            }

            p->alpha = 0.5f;
            p->alphavel = -1000.0f;
            p->color = 223 - (Q_rand() & 7);
            for (j = 0; j < 3; j++) {
                p->org[j] = move[j] + dir[j] * 3;
                p->vel[j] = 0;
            }
        }

        VectorAdd(move, vec, move);
    }
}


/*
===============
CL_ParticleSteamEffect

Puffs with velocity along direction, with some randomness thrown in
===============
*/
void CL_ParticleSteamEffect(const vec3_t org, const vec3_t dir, int color, int count, int magnitude)
{
    int         i, j;
    cparticle_t *p;
    float       d;
    vec3_t      r, u;

    MakeNormalVectors(dir, r, u);

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color + (Q_rand() & 7);

        for (j = 0; j < 3; j++)
            p->org[j] = org[j] + magnitude * 0.1f * crand();

        VectorScale(dir, magnitude, p->vel);
        d = crand() * magnitude / 3;
        VectorMA(p->vel, d, r, p->vel);
        d = crand() * magnitude / 3;
        VectorMA(p->vel, d, u, p->vel);

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY / 2;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}

void CL_ParticleSteamEffect2(cl_sustain_t *self)
{
    CL_ParticleSteamEffect(self->org, self->dir, self->color, self->count, self->magnitude);
    self->nextthink += 100;
}

/*
===============
CL_TrackerTrail
===============
*/
void CL_TrackerTrail(centity_t *ent, const vec3_t end)
{
    vec3_t      move;
    vec3_t      vec;
    vec3_t      forward, up, angle_dir;
    int         i, count, sign;
    cparticle_t *p;
    const int   dec = 3;
    float       dist;

    VectorSubtract(end, ent->lerp_origin, vec);
    count = VectorNormalize(vec) / dec;
    if (!count)
        return;

    VectorCopy(vec, forward);
    vectoangles2(forward, angle_dir);
    AngleVectors(angle_dir, NULL, NULL, up);

    VectorCopy(ent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    sign = ent->trailcount;
    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -2.0f;
        p->color = 0;
        dist = 8 * cosf(DotProduct(move, forward) * M_PIf / 64);
        if (sign & 1)
            dist = -dist;
        VectorMA(move, dist, up, p->org);
        VectorSet(p->vel, 0, 0, 5);

        VectorAdd(move, vec, move);
        sign ^= 1;
    }

    ent->trailcount = sign;
    VectorCopy(move, ent->lerp_origin);
}

// Marsaglia 1972 rejection method
static void RandomDir(vec3_t dir)
{
    float x, y, s, a;

    do {
        x = crand();
        y = crand();
        s = x * x + y * y;
    } while (s > 1);

    a = 2 * sqrtf(1 - s);
    dir[0] = x * a;
    dir[1] = y * a;
    dir[2] = -1 + 2 * s;
}

void CL_Tracker_Shell(const centity_t *ent, const vec3_t origin)
{
    vec3_t          org, dir, mid;
    int             i, count;
    cparticle_t     *p;
    float           radius, scale;

    if (cl.csr.extended) {
        VectorAvg(ent->mins, ent->maxs, mid);
        VectorAdd(origin, mid, org);
        radius = ent->radius;
        scale = Q_clipf(ent->radius / 40.0f, 1, 2);
        count = 300 * scale;
    } else {
        VectorCopy(origin, org);
        radius = 40.0f;
        scale = 1.0f;
        count = 300;
    }

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = INSTANT_PARTICLE;
        p->color = 0;
        p->scale = scale;

        RandomDir(dir);
        VectorMA(org, radius, dir, p->org);
    }
}

void CL_MonsterPlasma_Shell(const vec3_t origin)
{
    vec3_t          dir;
    int             i;
    cparticle_t     *p;

    for (i = 0; i < 40; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = INSTANT_PARTICLE;
        p->color = 0xe0;

        RandomDir(dir);
        VectorMA(origin, 10, dir, p->org);
    }
}

void CL_Widowbeamout(cl_sustain_t *self)
{
    static const byte   colortable[4] = {2 * 8, 13 * 8, 21 * 8, 18 * 8};
    vec3_t          dir;
    int             i;
    cparticle_t     *p;
    float           ratio;

    ratio = 1.0f - (self->endtime - cl.time) / 2100.0f;

    for (i = 0; i < 300; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = INSTANT_PARTICLE;
        p->color = colortable[Q_rand() & 3];

        RandomDir(dir);
        VectorMA(self->org, (45.0f * ratio), dir, p->org);
    }
}

void CL_Nukeblast(cl_sustain_t *self)
{
    static const byte   colortable[4] = {110, 112, 114, 116};
    vec3_t          dir;
    int             i;
    cparticle_t     *p;
    float           ratio;

    ratio = 1.0f - (self->endtime - cl.time) / 1000.0f;

    for (i = 0; i < 700; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = INSTANT_PARTICLE;
        p->color = colortable[Q_rand() & 3];

        RandomDir(dir);
        VectorMA(self->org, (200.0f * ratio), dir, p->org);
    }
}

void CL_WidowSplash(void)
{
    static const byte   colortable[4] = {2 * 8, 13 * 8, 21 * 8, 18 * 8};
    int         i;
    cparticle_t *p;
    vec3_t      dir;

    for (i = 0; i < 256; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = colortable[Q_rand() & 3];

        RandomDir(dir);
        VectorMA(te.pos1, 45.0f, dir, p->org);
        VectorScale(dir, 40.0f, p->vel);

        VectorClear(p->accel);
        p->alpha = 1.0f;

        p->alphavel = -0.8f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_TagTrail

===============
*/
void CL_TagTrail(centity_t *ent, const vec3_t end, int color)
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
CL_ColorExplosionParticles
===============
*/
void CL_ColorExplosionParticles(const vec3_t org, int color, int run)
{
    int         i, j;
    cparticle_t *p;

    for (i = 0; i < 128; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color + (Q_rand() % run);

        for (j = 0; j < 3; j++) {
            p->org[j] = org[j] + ((int)(Q_rand() % 32) - 16);
            p->vel[j] = (int)(Q_rand() % 256) - 128;
        }

        p->accel[0] = p->accel[1] = 0;
        p->accel[2] = -PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -0.4f / (0.6f + frand() * 0.2f);
    }
}

/*
===============
CL_ParticleSmokeEffect - like the steam effect, but unaffected by gravity
===============
*/
void CL_ParticleSmokeEffect(const vec3_t org, const vec3_t dir, int color, int count, int magnitude)
{
    int         i, j;
    cparticle_t *p;
    float       d;
    vec3_t      r, u;

    MakeNormalVectors(dir, r, u);

    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color + (Q_rand() & 7);

        for (j = 0; j < 3; j++)
            p->org[j] = org[j] + magnitude * 0.1f * crand();

        VectorScale(dir, magnitude, p->vel);
        d = crand() * magnitude / 3;
        VectorMA(p->vel, d, r, p->vel);
        d = crand() * magnitude / 3;
        VectorMA(p->vel, d, u, p->vel);

        VectorClear(p->accel);
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_BlasterParticles2

Wall impact puffs (Green)
===============
*/
void CL_BlasterParticles2(const vec3_t org, const vec3_t dir, unsigned int color)
{
    int         i, j;
    cparticle_t *p;
    float       d;
    int         count;

    count = 40;
    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = color + (Q_rand() & 7);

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
CL_BlasterTrail2

Green!
===============
*/
void CL_BlasterTrail2(centity_t *ent, const vec3_t end)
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
        p->color = 0xd0;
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
CL_IonripperTrail
===============
*/
void CL_IonripperTrail(centity_t *ent, const vec3_t end)
{
    vec3_t      move;
    vec3_t      vec;
    cparticle_t *p;
    const int   dec = 5;
    int         i, count, sign;

    VectorSubtract(end, ent->lerp_origin, vec);
    count = VectorNormalize(vec) / dec;
    if (!count)
        return;

    VectorCopy(ent->lerp_origin, move);
    VectorScale(vec, dec, vec);

    sign = ent->trailcount;
    for (i = 0; i < count; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;
        VectorClear(p->accel);

        p->time = cl.time;
        p->alpha = 0.5f;
        p->alphavel = -1.0f / (0.3f + frand() * 0.2f);
        p->color = 0xe4 + (Q_rand() & 3);

        VectorCopy(move, p->org);

        p->vel[0] = (sign & 1) ? 10 : -10;
        p->vel[1] = 0;
        p->vel[2] = 0;

        VectorAdd(move, vec, move);
        sign ^= 1;
    }

    ent->trailcount = sign;
    VectorCopy(move, ent->lerp_origin);
}

/*
===============
CL_TrapParticles
===============
*/
void CL_TrapParticles(centity_t *ent, const vec3_t origin)
{
    vec3_t      move;
    vec3_t      vec;
    vec3_t      start, end;
    float       len;
    int         j;
    cparticle_t *p;
    int         dec;

    if (cl.time - ent->fly_stoptime < 10)
        return;
    ent->fly_stoptime = cl.time;

    VectorCopy(origin, start);
    VectorCopy(origin, end);
    start[2] -= 14;
    end[2] += 50;

    VectorCopy(start, move);
    VectorSubtract(end, start, vec);
    len = VectorNormalize(vec);

    dec = 5;
    VectorScale(vec, 5, vec);

    // FIXME: this is a really silly way to have a loop
    while (len > 0) {
        len -= dec;

        p = CL_AllocParticle();
        if (!p)
            return;
        VectorClear(p->accel);

        p->time = cl.time;

        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.3f + frand() * 0.2f);
        p->color = 0xe0;
        for (j = 0; j < 3; j++) {
            p->org[j] = move[j] + crand();
            p->vel[j] = crand() * 15;
        }
        p->accel[2] = PARTICLE_GRAVITY;

        VectorAdd(move, vec, move);
    }

    {
        int         i, j, k;
        cparticle_t *p;
        float       vel;
        vec3_t      dir;
        vec3_t      org;

        VectorCopy(origin, org);

        for (i = -2; i <= 2; i += 4)
            for (j = -2; j <= 2; j += 4)
                for (k = -2; k <= 4; k += 4) {
                    p = CL_AllocParticle();
                    if (!p)
                        return;

                    p->time = cl.time;
                    p->color = 0xe0 + (Q_rand() & 3);

                    p->alpha = 1.0f;
                    p->alphavel = -1.0f / (0.3f + (Q_rand() & 7) * 0.02f);

                    p->org[0] = org[0] + i + ((Q_rand() & 23) * crand());
                    p->org[1] = org[1] + j + ((Q_rand() & 23) * crand());
                    p->org[2] = org[2] + k + ((Q_rand() & 23) * crand());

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
}

/*
===============
CL_ParticleEffect3
===============
*/
void CL_ParticleEffect3(const vec3_t org, const vec3_t dir, int color, int count)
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
        p->accel[2] = PARTICLE_GRAVITY;
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_BerserkSlamParticles
===============
*/
void CL_BerserkSlamParticles(const vec3_t org, const vec3_t dir)
{
    static const byte   colortable[4] = {110, 112, 114, 116};
    int         i;
    cparticle_t *p;
    float       d;
    vec3_t      r, u;

    MakeNormalVectors(dir, r, u);

    for (i = 0; i < 700; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = colortable[Q_rand() & 3];

        VectorCopy(org, p->org);

        d = frand() * 192;
        VectorScale(dir, d, p->vel);
        d = crand() * 192;
        VectorMA(p->vel, d, r, p->vel);
        d = crand() * 192;
        VectorMA(p->vel, d, u, p->vel);

        VectorClear(p->accel);
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_PowerSplash

TODO: differentiate screen/shield
===============
*/
void CL_PowerSplash(void)
{
    static const byte   colortable[4] = {208, 209, 210, 211};
    int         i;
    cparticle_t *p;
    vec3_t      org, dir, mid;
    centity_t   *ent;

    if ((unsigned)te.entity1 >= cl.csr.max_edicts)
        Com_Error(ERR_DROP, "%s: bad entity", __func__);

    ent = &cl_entities[te.entity1];
    if (ent->serverframe != cl.frame.number)
        return;

    VectorAvg(ent->mins, ent->maxs, mid);
    VectorAdd(ent->current.origin, mid, org);

    for (i = 0; i < 256; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = colortable[Q_rand() & 3];

        RandomDir(dir);
        VectorMA(org, ent->radius, dir, p->org);
        VectorScale(dir, 40.0f, p->vel);

        VectorClear(p->accel);
        p->alpha = 1.0f;

        p->alphavel = -1.0f / (0.5f + frand() * 0.3f);
    }
}

/*
===============
CL_TeleporterParticles
===============
*/
void CL_TeleporterParticles2(const vec3_t org)
{
    int         i;
    cparticle_t *p;
    vec3_t      dir;

    for (i = 0; i < 8; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xdb;

        RandomDir(dir);
        VectorMA(org, 30.0f, dir, p->org);
        p->org[2] += 20.0f;
        VectorScale(dir, -25.0f, p->vel);

        VectorClear(p->accel);
        p->alpha = 1.0f;

        p->alphavel = -0.8f;
    }
}

/*
===============
CL_HologramParticles
===============
*/
void CL_HologramParticles(const vec3_t org)
{
    int         i;
    cparticle_t *p;
    vec3_t      dir;
    float       ltime;
    vec3_t      axis[3];

    ltime = cl.time * 0.03f;
    VectorSet(dir, ltime, ltime, 0);
    AnglesToAxis(dir, axis);

    for (i = 0; i < NUMVERTEXNORMALS; i++) {
        p = CL_AllocParticle();
        if (!p)
            return;

        p->time = cl.time;
        p->color = 0xd0;

        VectorRotate(bytedirs[i], axis, dir);
        VectorMA(org, 100.0f, dir, p->org);

        VectorClear(p->vel);
        VectorClear(p->accel);

        p->alpha = 1.0f;
        p->alphavel = INSTANT_PARTICLE;
    }
}

/*
===============
CL_BarrelExplodingParticles
===============
*/
void CL_BarrelExplodingParticles(const vec3_t org)
{
    static const vec3_t ofs[6] = {
        { -10, 0, 40 },
        { 10, 0, 40 },
        { 0, 16, 30 },
        { 16, 0, 25 },
        { 0, -16, 20 },
        { -16, 0, 15 },
    };

    static const vec3_t dir[6] = {
        { 0, 0, 1 },
        { 0, 0, 1 },
        { 0, 1, 0 },
        { 1, 0, 0 },
        { 0, -1, 0 },
        { -1, 0, 0 },
    };

    static const byte color[4] = { 52, 64, 96, 112 };

    for (int i = 0; i < 6; i++) {
        vec3_t p;
        VectorAdd(org, ofs[i], p);
        for (int j = 0; j < 4; j++)
            CL_ParticleSmokeEffect(p, dir[i], color[j], 5, 40);
    }
}

/*
===============
Kingpin Flamethrower Linked-Node Stream System
===============
*/

#define MAX_FLAME_NODES         1024
#define FLAME_EMIT_INTERVAL_MS  16

typedef struct flame_node_s {
    vec3_t              org;
    vec3_t              vel;
    vec3_t              unitvel;
    float               age;
    float               lifetime;
    float               fadein_time;
    float               start_w;
    float               end_w;
    float               start_h;
    float               end_h;
    float               width;
    float               height;
    float               alpha;
    uint32_t            chain_id;
    bool                hit_wall;
    struct flame_node_s *next;
} flame_node_t;

typedef struct {
    flame_node_t    *head;
    vec3_t          last_forward;
    int             last_update_time;
    int             last_emit_time;
    uint32_t        chain_id;
    bool            firing_this_frame;
    bool            was_firing;
    bool            is_viewmodel;
} flame_stream_t;

static flame_node_t     cl_flame_nodes[MAX_FLAME_NODES];
static flame_node_t     *cl_free_flame_nodes;
static bool             cl_flame_pool_ready;
static flame_stream_t   cl_flame_streams[MAX_EDICTS];

void CL_ClearFlameStreams(void)
{
    memset(cl_flame_streams, 0, sizeof(cl_flame_streams));
    memset(cl_flame_nodes, 0, sizeof(cl_flame_nodes));

    cl_free_flame_nodes = &cl_flame_nodes[0];
    for (int i = 0; i < MAX_FLAME_NODES - 1; i++)
        cl_flame_nodes[i].next = &cl_flame_nodes[i + 1];
    cl_flame_nodes[MAX_FLAME_NODES - 1].next = NULL;
    cl_flame_pool_ready = true;
}

static flame_node_t *CL_AllocFlameNode(void)
{
    if (!cl_flame_pool_ready)
        CL_ClearFlameStreams();

    flame_node_t *n = cl_free_flame_nodes;
    if (!n)
        return NULL;

    cl_free_flame_nodes = n->next;
    memset(n, 0, sizeof(*n));
    return n;
}

static void CL_FreeFlameNode(flame_node_t *n)
{
    n->next = cl_free_flame_nodes;
    cl_free_flame_nodes = n;
}

/*
===============
CL_FlameEffects
Kingpin protocol 32 flamethrower active weapon fire jet & dynamic lighting.
Triggered when entity has RF2_FLAMETHROWER or RF2_FLAMESHOOTER.
===============
*/
void CL_FlameEffects(const centity_t *cent, const entity_t *ent)
{
    static const vec3_t muzzle_mins = { -2.0f, -2.0f, -4.0f };
    static const vec3_t muzzle_maxs = {  2.0f,  2.0f,  4.0f };

    vec3_t forward, right, up, angles;
    vec3_t muzzle, start, end, mid;
    trace_t tr;
    int entnum = cent->current.s.number;
    bool is_firstperson = (entnum == cl.frame.clientNum + 1 && !cl.thirdPersonView);
    flame_stream_t *stream;
    float frac, range;

    if (entnum < 0 || entnum >= MAX_EDICTS)
        return;

    if (!cl_flame_pool_ready)
        CL_ClearFlameStreams();

    stream = &cl_flame_streams[entnum];
    stream->firing_this_frame = true;
    stream->is_viewmodel = is_firstperson;

    if (is_firstperson) {
        VectorCopy(cl.refdef.viewangles, angles);
        AngleVectors(angles, forward, right, up);

        float hand_mult = 1.0f;
        if (info_hand && info_hand->integer == 1)
            hand_mult = -1.0f;
        else if (info_hand && info_hand->integer == 2)
            hand_mult = 0.0f;

        VectorCopy(cl.refdef.vieworg, muzzle);
        VectorMA(muzzle, 24.0f, forward, muzzle);
        VectorMA(muzzle, hand_mult * 7.2f, right, muzzle);
        VectorMA(muzzle, -5.8f, up, muzzle);
    } else if (cent->current.s.modelindex == MODELINDEX_PLAYER) {
        VectorCopy(ent->angles, angles);
        AngleVectors(angles, forward, right, up);
        VectorCopy(ent->origin, muzzle);
        float z_offset = (cent->maxs[2] > 0 && cent->maxs[2] < 20) ? 16.0f : 30.5f;
        muzzle[2] += z_offset;
        VectorMA(muzzle, 24.0f, forward, muzzle);
        VectorMA(muzzle, 7.0f, right, muzzle);
        VectorMA(muzzle, -5.5f, up, muzzle);
    } else {
        VectorCopy(ent->angles, angles);
        AngleVectors(angles, forward, right, up);
        VectorCopy(ent->origin, muzzle);
        VectorMA(muzzle, 16.0f, forward, muzzle);
    }

    VectorCopy(forward, stream->last_forward);

    // Trace ahead for solid obstacles or water
    VectorCopy(muzzle, start);
    VectorMA(start, 8.0f, up, start);
    VectorMA(start, 720.0f, forward, end);
    CL_Trace(&tr, start, end, muzzle_mins, muzzle_maxs, MASK_SOLID | MASK_WATER);

    frac = tr.fraction;
    if (is_firstperson && frac > 0.2f)
        frac = min(frac + 0.12f, 1.0f);
    range = frac * 720.0f;

    // Dynamic lighting: cyan-blue nozzle ignition + warm mid-stream glow
    V_AddLight(muzzle, 140 + (Q_rand() & 31), 0.35f, 0.65f, 1.0f);
    VectorMA(muzzle, min(90.0f, range * 0.5f), forward, mid);
    V_AddLight(mid, 180 + (Q_rand() & 31), 1.0f, 0.48f, 0.12f);

    if (tr.fraction < 1.0f && !(tr.contents & MASK_WATER)) {
        vec3_t impact_light;
        VectorMA(tr.endpos, 10.0f, tr.plane.normal, impact_light);
        V_AddLight(impact_light, 140 + (Q_rand() & 31), 1.0f, 0.50f, 0.15f);
    }

    // Do not ignite underwater right at the nozzle
    if (range <= 48.0f && (tr.contents & MASK_WATER)) {
        stream->was_firing = false;
        return;
    }

    if (!stream->was_firing) {
        stream->chain_id++;
        stream->was_firing = true;
        stream->last_update_time = cl.time;
    }

    // Emit a new flame node along the jet
    if (!stream->head || cl.time < stream->last_emit_time ||
        (cl.time - stream->last_emit_time) >= FLAME_EMIT_INTERVAL_MS) {
        flame_node_t *node = CL_AllocFlameNode();
        if (node) {
            vec3_t spawn_org;
            float rnd_scale = 0.7f + frand() * 0.6f;
            float start_sz = 16.0f * (rnd_scale + 1.0f) * 0.5f;

            VectorCopy(muzzle, spawn_org);
            if (is_firstperson) {
                float hand_mult = (info_hand && info_hand->integer == 1) ? -1.0f :
                                  (info_hand && info_hand->integer == 2) ? 0.0f : 1.0f;
                VectorMA(spawn_org, hand_mult * 4.0f, right, spawn_org);
            }

            VectorCopy(spawn_org, node->org);
            VectorScale(forward, 900.0f, node->vel);
            VectorCopy(forward, node->unitvel);

            node->start_w = start_sz;
            node->start_h = start_sz;
            node->end_w = 300.0f * rnd_scale;
            node->end_h = 223.0f * rnd_scale;
            node->width = start_sz;
            node->height = start_sz;
            node->lifetime = 0.8f;
            node->fadein_time = 0.117f;
            node->age = 0.0f;
            node->alpha = 1.0f;
            node->chain_id = stream->chain_id;
            node->hit_wall = false;

            node->next = stream->head;
            stream->head = node;
            stream->last_emit_time = cl.time;
        }
    }

    // Volumetric radial blue ignition cone projecting forward from the nozzle
    if (cl_img_fthrow_blue && range > 48.0f) {
        vec3_t cone_org, fin_ang;
        float cone_w = min(56.0f, range * 0.6f);
        float cone_h = 14.0f;
        uint64_t cone_flags = RF_KP_FX_SPRITE | RF_KP_ADDITIVE | RF_KP_ORIENTED_QUAD | RF_TRANSLUCENT;

        VectorMA(muzzle, cone_w * 0.5f, forward, cone_org);

        VectorCopy(angles, fin_ang);
        fin_ang[ROLL] += 23.0f - (float)(Q_rand() % 6);

        for (float roll = -90.0f; roll < 90.0f; roll += 22.5f) {
            entity_t fin = { 0 };
            fin.skin = cl_img_fthrow_blue;
            fin.flags = cone_flags;
            VectorCopy(cone_org, fin.origin);
            VectorCopy(fin_ang, fin.angles);
            fin.angles[ROLL] += roll;
            fin.scale = cone_w;
            fin.oldorigin[0] = cone_h;
            fin.alpha = 0.25f;
            V_AddEntity(&fin);
        }
    }
}

/*
===============
CL_AddFlameStreams
Advances and renders all active Kingpin flamethrower chains (including streams
continuing to billow and burn out after the trigger is released).
===============
*/
void CL_AddFlameStreams(void)
{
    static const vec3_t junc_mins = { -16.0f, -16.0f, -16.0f };
    static const vec3_t junc_maxs = {  16.0f,  16.0f,  16.0f };

    if (!cl_flame_pool_ready)
        return;

    for (int e = 0; e < MAX_EDICTS; e++) {
        flame_stream_t *stream = &cl_flame_streams[e];
        float dt;

        if (!stream->firing_this_frame)
            stream->was_firing = false;
        stream->firing_this_frame = false;

        if (!stream->head)
            continue;

        if (stream->last_update_time <= 0 || cl.time < stream->last_update_time)
            dt = 0.016f;
        else
            dt = Q_clipf((cl.time - stream->last_update_time) * 0.001f, 0.0f, 0.1f);
        stream->last_update_time = cl.time;

        // 1. Advance physics, wall-clip/slide, and prune expired nodes
        flame_node_t **pp = &stream->head;
        while (*pp) {
            flame_node_t *node = *pp;
            vec3_t oldorg;
            trace_t tr;

            VectorCopy(node->org, oldorg);

            if (node->age < node->fadein_time) {
                float step = stream->is_viewmodel ? node->fadein_time : (node->fadein_time * 0.5f);
                node->age = node->fadein_time;
                VectorMA(node->org, step, node->vel, node->org);
            } else {
                node->age += dt;
                VectorMA(node->org, dt, node->vel, node->org);
            }

            if (node->age >= node->lifetime) {
                *pp = node->next;
                CL_FreeFlameNode(node);
                continue;
            }

            CL_Trace(&tr, oldorg, node->org, junc_mins, junc_maxs, MASK_SOLID);
            if (tr.fraction < 1.0f && !tr.startsolid) {
                float backoff = DotProduct(node->vel, tr.plane.normal);
                VectorCopy(tr.endpos, node->org);
                VectorMA(node->vel, -backoff, tr.plane.normal, node->vel);
                VectorCopy(node->vel, node->unitvel);
                VectorNormalize(node->unitvel);

                if (!node->hit_wall) {
                    VectorScale(node->vel, 0.5f, node->vel);
                    node->end_w = (node->width < node->end_w) ? (node->end_w * 0.75f) : node->width;
                    node->end_h = (node->height < node->end_h) ? (node->end_h * 0.75f) : node->height;
                    node->hit_wall = true;
                }
            }

            float life_frac = node->age / node->lifetime;
            node->alpha = 1.5f * (1.0f - life_frac);

            if (life_frac < 0.15f) {
                node->width = node->start_w;
                node->height = node->start_h;
            } else if (life_frac > 0.70f) {
                float half = node->lifetime * 0.5f;
                float shrink = (node->age - half) * (dt * 0.7f) / half;
                node->width  = max(1.0f, node->width  - (node->end_w - node->start_w) * shrink);
                node->height = max(1.0f, node->height - (node->end_h - node->start_h) * shrink);
            } else {
                float grow = (life_frac - 0.15f) / 0.55f;
                node->width  = node->start_w + (node->end_w - node->start_w) * grow;
                node->height = node->start_h + (node->end_h - node->start_h) * grow;
            }

            pp = &node->next;
        }

        // 2. Render billboard chain between consecutive nodes in the same burst
        for (flame_node_t *curr = stream->head; curr && curr->next; curr = curr->next) {
            flame_node_t *next = curr->next;
            vec3_t dir, to_view;
            float dist, dot, step, life_frac;
            int frame;

            if (curr->chain_id != next->chain_id || next->alpha <= 0.0f)
                continue;

            life_frac = curr->age / curr->lifetime;
            frame = (int)(life_frac * 16.0f);
            if (frame < 0 || frame >= 14)
                continue;

            VectorSubtract(next->org, curr->org, dir);
            dist = VectorNormalize(dir);
            if (dist > 128.0f || DotProduct(next->unitvel, curr->unitvel) <= 0.2f)
                dist = 1.0f;

            VectorSubtract(curr->org, cl.refdef.vieworg, to_view);
            VectorNormalize(to_view);
            VectorAdd(to_view, stream->last_forward, to_view);
            VectorNormalize(to_view);
            dot = fabsf(DotProduct(dir, to_view));

            step = (dot * dot * dot * 0.7f + 0.3f) *
                   (curr->width + (next->width - curr->width) * life_frac) * 1.2f;
            if (stream->is_viewmodel) {
                if (curr->width < 64.0f)
                    step *= (curr->width * (1.0f / 64.0f) + 1.0f) * 0.5f;
            } else {
                step *= 0.5f;
            }
            if (step < curr->width * 0.1f)
                step = max(1.0f, curr->width * 0.1f);
            if (dist / step > 16.0f)
                step = dist / 16.0f;

            for (float t = 0.0f; t < dist; t += step) {
                vec3_t pos;
                float seg_frac = (dist > 0.0f) ? (t / dist) : 0.0f;
                float w = curr->width + (next->width - curr->width) * seg_frac;
                float h = (curr->height + (next->height - curr->height) * seg_frac) * 1.4f;

                VectorMA(curr->org, t, dir, pos);
                pos[2] += life_frac * 64.0f;
                if (!stream->is_viewmodel)
                    pos[2] -= 8.0f;

                if (cl_img_explode1) {
                    entity_t spr = { 0 };
                    spr.skin = cl_img_explode1;
                    spr.flags = RF_KP_FX_SPRITE | RF_KP_ADDITIVE | RF_KP_SHEET_4X4 | RF_TRANSLUCENT;
                    spr.frame = (unsigned)frame;
                    VectorCopy(pos, spr.origin);
                    spr.scale = w;
                    spr.oldorigin[0] = h;
                    spr.alpha = 1.0f;
                    V_AddEntity(&spr);
                } else {
                    cparticle_t *p = CL_AllocParticle();
                    if (p) {
                        p->time = cl.time;
                        p->color = -1;
                        p->rgba.u32 = MakeColor(255, 160, 30, 220);
                        p->scale = max(1.5f, w * 0.05f);
                        VectorCopy(pos, p->org);
                        VectorClear(p->vel);
                        VectorSet(p->accel, 0, 0, 20.0f);
                        p->alpha = 1.0f - life_frac;
                        p->alphavel = -8.0f;
                    }
                }
            }
        }
    }
}

/*
===============
CL_FlamePilotViewEffect
Idle blue pilot light at the first-person flamethrower nozzle.
Flickering blue flame tongue and gentle blue glow matching flamepilot.wav.
===============
*/
void CL_FlamePilotViewEffect(void)
{
    vec3_t forward, right, up, muzzle;
    cparticle_t *p;

    VectorCopy(cl.v_forward, forward);
    VectorCopy(cl.v_right, right);
    VectorCopy(cl.v_up, up);

    float hand_mult = 1.0f;
    if (info_hand && info_hand->integer == 1)
        hand_mult = -1.0f;
    else if (info_hand && info_hand->integer == 2)
        hand_mult = 0.0f;

    VectorCopy(cl.refdef.vieworg, muzzle);
    VectorMA(muzzle, 19.5f, forward, muzzle);
    VectorMA(muzzle, hand_mult * 7.2f, right, muzzle);
    VectorMA(muzzle, -6.0f, up, muzzle);

    // Subtle blue pilot flicker light
    V_AddLight(muzzle, 35.0f + (Q_rand() & 15), 0.25f, 0.55f, 1.0f);

    if (cl_img_fthrow_blue) {
        entity_t pilot = { 0 };
        float jitter = 0.85f + frand() * 0.3f;
        pilot.skin = cl_img_fthrow_blue;
        pilot.flags = RF_KP_FX_SPRITE | RF_KP_ADDITIVE | RF_DEPTHHACK | RF_TRANSLUCENT;
        VectorCopy(muzzle, pilot.origin);
        pilot.origin[2] += 0.5f + frand() * 0.5f;
        pilot.scale = 3.2f * jitter;
        pilot.oldorigin[0] = 4.5f * jitter;
        pilot.alpha = 0.75f + frand() * 0.2f;
        V_AddEntity(&pilot);
        return;
    }

    // Particle fallback if sprites/fthrow_blue4.tga is unavailable
    for (int i = 0; i < 2; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;

        p->time = cl.time;
        p->color = -1;
        if (i == 0) {
            p->rgba.u32 = MakeColor(60 + (Q_rand() & 30), 180 + (Q_rand() & 40), 255, 235);
            p->scale = 0.35f + frand() * 0.15f;
        } else {
            p->rgba.u32 = MakeColor(30 + (Q_rand() & 20), 110 + (Q_rand() & 30), 240, 180);
            p->scale = 0.45f + frand() * 0.20f;
        }

        VectorCopy(muzzle, p->org);
        VectorMA(p->org, frand() * 1.5f, forward, p->org);
        VectorMA(p->org, crand() * 0.8f, right, p->org);
        VectorMA(p->org, crand() * 0.8f, up, p->org);

        VectorScale(forward, 15.0f + frand() * 10.0f, p->vel);
        VectorMA(p->vel, crand() * 5.0f, right, p->vel);
        p->vel[2] += 20.0f + frand() * 12.0f;

        VectorSet(p->accel, 0, 0, 10.0f);
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.07f + frand() * 0.05f);
    }
}

/*
===============
CL_FlamePilotEntityEffect
Idle blue pilot light at the third-person held flamethrower nozzle.
===============
*/
void CL_FlamePilotEntityEffect(const centity_t *cent, const entity_t *ent)
{
    // First-person local player is handled by CL_FlamePilotViewEffect
    if (cent->current.s.number == cl.frame.clientNum + 1 && !cl.thirdPersonView)
        return;

    vec3_t forward, right, up, muzzle;
    cparticle_t *p;

    AngleVectors(ent->angles, forward, right, up);
    VectorCopy(ent->origin, muzzle);
    float z_offset = (cent->maxs[2] > 0 && cent->maxs[2] < 20) ? 16.0f : 32.5f;
    muzzle[2] += z_offset;
    VectorMA(muzzle, 25.0f, forward, muzzle);
    VectorMA(muzzle, 7.0f, right, muzzle);
    VectorMA(muzzle, -5.5f, up, muzzle);

    V_AddLight(muzzle, 30.0f + (Q_rand() & 15), 0.2f, 0.5f, 0.9f);

    if (cl_img_fthrow_blue) {
        entity_t pilot = { 0 };
        float jitter = 0.85f + frand() * 0.3f;
        pilot.skin = cl_img_fthrow_blue;
        pilot.flags = RF_KP_FX_SPRITE | RF_KP_ADDITIVE | RF_TRANSLUCENT;
        VectorCopy(muzzle, pilot.origin);
        pilot.scale = 4.0f * jitter;
        pilot.oldorigin[0] = 5.5f * jitter;
        pilot.alpha = 0.7f + frand() * 0.2f;
        V_AddEntity(&pilot);
        return;
    }

    p = CL_AllocParticle();
    if (!p)
        return;

    p->time = cl.time;
    p->color = -1;
    p->rgba.u32 = MakeColor(50 + (Q_rand() & 30), 160 + (Q_rand() & 50), 255, 210);
    p->scale = 0.5f + frand() * 0.25f;

    VectorCopy(muzzle, p->org);
    VectorMA(p->org, frand() * 2.0f, forward, p->org);
    VectorMA(p->org, crand() * 1.0f, right, p->org);
    VectorMA(p->org, crand() * 1.0f, up, p->org);

    VectorScale(forward, 12.0f + frand() * 8.0f, p->vel);
    p->vel[2] += 18.0f + frand() * 10.0f;

    VectorSet(p->accel, 0, 0, 8.0f);
    p->alpha = 1.0f;
    p->alphavel = -1.0f / (0.08f + frand() * 0.06f);
}

/*
===============
CL_BurningBodyEffects
Kingpin protocol 32 on-fire effect (EF_KP_FLAMETHROWER).
Engulfs a burning player or actor in flickering fire tongues and rising smoke.
===============
*/
void CL_BurningBodyEffects(const centity_t *cent, const entity_t *ent)
{
    cparticle_t *p;
    int i;
    float height = (cent->maxs[2] > 0) ? cent->maxs[2] : 48.0f;
    float rad = (cent->maxs[0] > 0) ? cent->maxs[0] * 0.7f : 12.0f;

    // Flickering warm orange illumination centered on the burning body
    V_AddLight(ent->origin, 140 + (Q_rand() & 31), 1.0f, 0.50f, 0.10f);

    // 1. Burning flame tongues erupting across torso and limbs
    for (i = 0; i < 3; i++) {
        p = CL_AllocParticle();
        if (!p)
            break;

        p->time = cl.time;
        p->color = -1;

        if (Q_rand() & 1)
            p->rgba.u32 = MakeColor(255, 190 + (Q_rand() & 40), 30, 230);
        else
            p->rgba.u32 = MakeColor(255, 120 + (Q_rand() & 50), 15, 210);

        p->scale = 1.3f + frand() * 0.9f;

        p->org[0] = ent->origin[0] + crand() * rad;
        p->org[1] = ent->origin[1] + crand() * rad;
        p->org[2] = ent->origin[2] + frand() * height;

        p->vel[0] = crand() * 15.0f;
        p->vel[1] = crand() * 15.0f;
        p->vel[2] = 45.0f + frand() * 45.0f;

        VectorSet(p->accel, 0, 0, 30.0f);
        p->alpha = 1.0f;
        p->alphavel = -1.0f / (0.22f + frand() * 0.15f);
    }

    // 2. Thick dark smoke billowing upward from the burning body
    p = CL_AllocParticle();
    if (p) {
        p->time = cl.time;
        p->color = -1;
        p->rgba.u32 = MakeColor(55, 48, 45, 55);
        p->scale = 2.2f + frand() * 1.3f;

        p->org[0] = ent->origin[0] + crand() * (rad * 0.8f);
        p->org[1] = ent->origin[1] + crand() * (rad * 0.8f);
        p->org[2] = ent->origin[2] + height * 0.7f + frand() * 10.0f;

        p->vel[0] = crand() * 18.0f;
        p->vel[1] = crand() * 18.0f;
        p->vel[2] = 65.0f + frand() * 35.0f;

        VectorSet(p->accel, 0, 0, 20.0f);
        p->alpha = 0.50f;
        p->alphavel = -1.0f / (0.45f + frand() * 0.25f);
    }
}
