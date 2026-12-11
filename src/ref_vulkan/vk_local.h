/*
Copyright (C) 2026 OpenKP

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

#pragma once

#include "shared/shared.h"
#include "common/bsp.h"
#include "common/common.h"
#include "common/cvar.h"
#include "common/math.h"
#include "common/zone.h"
#include "client/client.h"
#include "client/video.h"
#include "refresh/refresh.h"
#include "../refresh/images.h"

#include <vulkan/vulkan.h>

#define MAX_FRAMES_IN_FLIGHT 2
#define MAX_VK_DLIGHTS       16

typedef struct {
    float view_proj[16];
    float view_org[4];      /* xyz, time */
    float view_right[4];    /* xyz, fog_density */
    float view_up[4];       /* xyz, sky_fog_density */
    float fog_color[4];     /* rgb, enabled (0 or 1) */
    struct {
        float origin[4];    /* xyz, radius */
        float color[4];     /* rgb, pad */
    } dlights[MAX_VK_DLIGHTS];
    uint32_t num_dlights;
    uint32_t pad[3];
} vk_scene_ubo_t;

typedef struct {
    bool initialized;

    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical_device;
    VkDevice device;

    uint32_t graphics_family;
    uint32_t present_family;
    VkQueue graphics_queue;
    VkQueue present_queue;

    VkSwapchainKHR swapchain;
    VkFormat swapchain_format;
    VkFormat depth_format;
    VkExtent2D swapchain_extent;
    uint32_t image_count;
    VkImage *images;
    VkImageView *image_views;
    VkImage depth_image;
    VkDeviceMemory depth_memory;
    VkImageView depth_view;
    VkFramebuffer *framebuffers;
    VkRenderPass render_pass;

    VkCommandPool command_pool;
    VkCommandBuffer command_buffers[MAX_FRAMES_IN_FLIGHT];

    VkSemaphore image_available[MAX_FRAMES_IN_FLIGHT];
    VkSemaphore render_finished[MAX_FRAMES_IN_FLIGHT];
    VkFence in_flight[MAX_FRAMES_IN_FLIGHT];

    uint32_t frame_index;
    uint32_t image_index;
    bool frame_active;
    bool in_swapchain_pass;
    bool swapchain_dirty;

    bool has_anisotropy;
    float max_anisotropy;
    VkSampleCountFlagBits msaa_samples;

    /* Offscreen HDR + MSAA + Bloom targets */
    VkRenderPass hdr_render_pass;
    VkFramebuffer hdr_framebuffer;
    VkImage hdr_color_image;
    VkDeviceMemory hdr_color_mem;
    VkImageView hdr_color_view;
    VkImage hdr_resolve_image;
    VkDeviceMemory hdr_resolve_mem;
    VkImageView hdr_resolve_view;
    VkImage hdr_depth_image;
    VkDeviceMemory hdr_depth_mem;
    VkImageView hdr_depth_view;
    VkDescriptorSet hdr_resolve_desc;

    VkRenderPass bloom_render_pass;
    VkExtent2D bloom_extent;
    VkFramebuffer bloom_fb[2];
    VkImage bloom_image[2];
    VkDeviceMemory bloom_mem[2];
    VkImageView bloom_view[2];
    VkDescriptorSet bloom_desc[2];
    VkSampler linear_clamp_sampler;

    VkDescriptorSetLayout tex_set_layout;
    VkDescriptorPool tex_desc_pool;

    VkDescriptorSetLayout ubo_set_layout;
    VkDescriptorPool ubo_desc_pool;
    VkBuffer scene_ubo_buf[MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory scene_ubo_mem[MAX_FRAMES_IN_FLIGHT];
    void *scene_ubo_mapped[MAX_FRAMES_IN_FLIGHT];
    VkDescriptorSet scene_ubo_set[MAX_FRAMES_IN_FLIGHT];
} vk_ctx_t;

extern vk_ctx_t vk;

uint32_t VK_FindMemoryType(uint32_t type_filter, VkMemoryPropertyFlags properties);
bool VK_CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                     VkMemoryPropertyFlags properties,
                     VkBuffer *buffer, VkDeviceMemory *memory);
VkCommandBuffer VK_BeginSingleTimeCommands(void);
void VK_EndSingleTimeCommands(VkCommandBuffer cmd);
VkShaderModule VK_CreateShaderModule(const uint32_t *code, size_t size);
void VK_BuildFrustumMatrix(float *out, float fov_x, float fov_y, float znear, float zfar);
void VK_BuildViewMatrix(float *out, const vec3_t org, const vec3_t angles);
void VK_Mat4Mul(float *out, const float *a, const float *b);
void VK_EnsureSwapchainPass(void);

static inline void VK_MatrixFromOriginAxis(const vec3_t origin, const vec3_t axis[3], float *out)
{
    out[ 0] = axis[0][0]; out[ 1] = axis[0][1]; out[ 2] = axis[0][2]; out[ 3] = 0.0f;
    out[ 4] = axis[1][0]; out[ 5] = axis[1][1]; out[ 6] = axis[1][2]; out[ 7] = 0.0f;
    out[ 8] = axis[2][0]; out[ 9] = axis[2][1]; out[10] = axis[2][2]; out[11] = 0.0f;
    out[12] = origin[0];  out[13] = origin[1];  out[14] = origin[2];  out[15] = 1.0f;
}

/* vk_images.c */
#define VK_TEXNUM_WHITE     (MAX_RIMAGES + 1)
#define VK_TEXNUM_RAW       (MAX_RIMAGES + 2)
#define VK_TEXNUM_LIGHTMAP  (MAX_RIMAGES + 3)
#define VK_TOTAL_TEX_SLOTS  (MAX_RIMAGES + 8)

bool VK_InitTextures(void);
void VK_ShutdownTextures(void);
void VK_IMG_Load(image_t *image, byte *pic);
void VK_IMG_Unload(image_t *image);
void VK_UpdateRawTexture(int pic_w, int pic_h, const uint32_t *pic);
bool VK_UploadTextureSlot(unsigned slot, uint32_t width, uint32_t height,
                          const void *rgba, bool nearest, bool repeat, bool mipmap);
VkDescriptorSet VK_GetTextureDescriptor(unsigned texnum);

/* vk_draw.c */
bool VK_Init2D(void);
void VK_Shutdown2D(void);
void VK_BeginFrame2D(void);
void VK_Flush2D(void);

void VK_R_ClearColor(void);
void VK_R_SetAlpha(float alpha);
void VK_R_SetColor(uint32_t color);
void VK_R_SetClipRect(const clipRect_t *clip);
float VK_R_ClampScale(cvar_t *var);
void VK_R_SetScale(float scale);
void VK_R_DrawChar(int x, int y, int flags, int ch, qhandle_t font);
int VK_R_DrawString(int x, int y, int flags, size_t maxChars, const char *string, qhandle_t font);
void VK_R_DrawSizedString(int x, int y, int cw, int ch, int flags, const char *string, qhandle_t font);
void VK_R_DrawPic(int x, int y, qhandle_t pic);
void VK_R_DrawStretchPic(int x, int y, int w, int h, qhandle_t pic);
void VK_R_DrawKeepAspectPic(int x, int y, int w, int h, qhandle_t pic);
void VK_R_DrawStretchRaw(int x, int y, int w, int h);
void VK_R_UpdateRawPic(int pic_w, int pic_h, const uint32_t *pic);
void VK_R_TileClear(int x, int y, int w, int h, qhandle_t pic);
void VK_R_DrawFill8(int x, int y, int w, int h, int c);
void VK_R_DrawFill32(int x, int y, int w, int h, uint32_t color);

/* vk_world.c */
bool VK_InitWorld(void);
void VK_ShutdownWorld(void);
void VK_LoadWorld(const char *name);
void VK_FreeWorld(void);
float VK_WorldSize(void);
void VK_R_SetSky(const char *name, float rotate, bool autorotate, const vec3_t axis);
void VK_R_LightPoint(const vec3_t origin, vec3_t light);
void VK_DrawWorld(const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor);
void VK_DrawBrushModel(const entity_t *ent, const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor);

/* vk_models.c */
bool VK_InitModels(void);
void VK_ShutdownModels(void);
qhandle_t VK_R_RegisterModel(const char *name);
void VK_FreeUnusedModels(void);
void VK_FreeAllModels(void);
bool VK_IsBrushModel(qhandle_t h);
void VK_DrawEntitiesAndFX(const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor);
