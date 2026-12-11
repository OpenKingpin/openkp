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

#include "vk_local.h"

#include "ui_2d_vert_spv.h"
#include "ui_2d_frag_spv.h"

#define MAX_2D_VERTS 65536

typedef struct {
    float x, y;
    float u, v;
    uint32_t color;
} vk2d_vert_t;

static struct {
    VkPipelineLayout pipeline_layout;
    VkPipeline pipeline;
    VkRenderPass pipeline_render_pass;

    VkBuffer vbo[MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory vbo_mem[MAX_FRAMES_IN_FLIGHT];
    vk2d_vert_t *vbo_mapped[MAX_FRAMES_IN_FLIGHT];

    uint32_t batch_start;
    uint32_t batch_verts;
    unsigned cur_texnum;

    color_t colors[2];
    float scale;
    float ortho_w;
    float ortho_h;
    bool scissor;
    VkRect2D scissor_rect;
} vk2d;

static VkShaderModule create_shader_module(const uint32_t *code, size_t size)
{
    VkShaderModuleCreateInfo smci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = size,
        .pCode = code,
    };
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(vk.device, &smci, NULL, &mod) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return mod;
}

static bool ensure_pipeline(void)
{
    if (vk2d.pipeline && vk2d.pipeline_render_pass == vk.render_pass)
        return true;

    if (vk2d.pipeline) {
        vkDestroyPipeline(vk.device, vk2d.pipeline, NULL);
        vk2d.pipeline = VK_NULL_HANDLE;
    }

    VkShaderModule vert = create_shader_module(ui_2d_vert_spv, sizeof(ui_2d_vert_spv));
    VkShaderModule frag = create_shader_module(ui_2d_frag_spv, sizeof(ui_2d_frag_spv));
    if (!vert || !frag) {
        if (vert) vkDestroyShaderModule(vk.device, vert, NULL);
        if (frag) vkDestroyShaderModule(vk.device, frag, NULL);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vert,
            .pName = "main",
        },
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = frag,
            .pName = "main",
        },
    };

    VkVertexInputBindingDescription bind_desc = {
        .binding = 0,
        .stride = sizeof(vk2d_vert_t),
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };

    VkVertexInputAttributeDescription attr_descs[3] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(vk2d_vert_t, x) },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(vk2d_vert_t, u) },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = offsetof(vk2d_vert_t, color) },
    };

    VkPipelineVertexInputStateCreateInfo vertex_input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &bind_desc,
        .vertexAttributeDescriptionCount = 3,
        .pVertexAttributeDescriptions = attr_descs,
    };

    VkPipelineInputAssemblyStateCreateInfo input_asm = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };

    VkPipelineViewportStateCreateInfo viewport_state = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };

    VkPipelineRasterizationStateCreateInfo raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .lineWidth = 1.0f,
    };

    VkPipelineMultisampleStateCreateInfo msaa = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };

    VkPipelineDepthStencilStateCreateInfo depth = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_FALSE,
        .depthWriteEnable = VK_FALSE,
    };

    VkPipelineColorBlendAttachmentState blend_att = {
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };

    VkPipelineColorBlendStateCreateInfo blend = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &blend_att,
    };

    VkDynamicState dyn_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = dyn_states,
    };

    VkGraphicsPipelineCreateInfo pci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_asm,
        .pViewportState = &viewport_state,
        .pRasterizationState = &raster,
        .pMultisampleState = &msaa,
        .pDepthStencilState = &depth,
        .pColorBlendState = &blend,
        .pDynamicState = &dyn,
        .layout = vk2d.pipeline_layout,
        .renderPass = vk.render_pass,
        .subpass = 0,
    };

    VkResult res = vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vk2d.pipeline);
    vkDestroyShaderModule(vk.device, vert, NULL);
    vkDestroyShaderModule(vk.device, frag, NULL);

    if (res != VK_SUCCESS)
        return false;

    vk2d.pipeline_render_pass = vk.render_pass;
    return true;
}

bool VK_Init2D(void)
{
    memset(&vk2d, 0, sizeof(vk2d));
    vk2d.colors[0].u32 = U32_WHITE;
    vk2d.colors[1].u32 = U32_WHITE;
    vk2d.scale = 1.0f;

    VkPushConstantRange pc_range = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .offset = 0,
        .size = sizeof(float) * 2,
    };

    VkPipelineLayoutCreateInfo plci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &vk.tex_set_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pc_range,
    };
    if (vkCreatePipelineLayout(vk.device, &plci, NULL, &vk2d.pipeline_layout) != VK_SUCCESS)
        return false;

    VkDeviceSize buf_size = sizeof(vk2d_vert_t) * MAX_2D_VERTS;
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (!VK_CreateBuffer(buf_size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &vk2d.vbo[i], &vk2d.vbo_mem[i]))
            return false;
        vkMapMemory(vk.device, vk2d.vbo_mem[i], 0, buf_size, 0, (void **)&vk2d.vbo_mapped[i]);
    }

    return true;
}

void VK_Shutdown2D(void)
{
    if (vk.device) {
        if (vk2d.pipeline)
            vkDestroyPipeline(vk.device, vk2d.pipeline, NULL);
        if (vk2d.pipeline_layout)
            vkDestroyPipelineLayout(vk.device, vk2d.pipeline_layout, NULL);

        for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            if (vk2d.vbo_mapped[i])
                vkUnmapMemory(vk.device, vk2d.vbo_mem[i]);
            if (vk2d.vbo[i])
                vkDestroyBuffer(vk.device, vk2d.vbo[i], NULL);
            if (vk2d.vbo_mem[i])
                vkFreeMemory(vk.device, vk2d.vbo_mem[i], NULL);
        }
    }
    memset(&vk2d, 0, sizeof(vk2d));
}

void VK_BeginFrame2D(void)
{
    vk2d.batch_start = 0;
    vk2d.batch_verts = 0;
    vk2d.cur_texnum = 0;
    vk2d.scale = 1.0f;
    vk2d.ortho_w = (float)r_config.width;
    vk2d.ortho_h = (float)r_config.height;
    vk2d.scissor = false;
    vk2d.colors[0].u32 = U32_WHITE;
    vk2d.colors[1].u32 = U32_WHITE;
}

void VK_Flush2D(void)
{
    if (!vk.frame_active || vk2d.batch_verts == 0)
        return;

    VK_EnsureSwapchainPass();

    if (!ensure_pipeline()) {
        vk2d.batch_verts = 0;
        return;
    }

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk2d.pipeline);

    VkViewport vp = {
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)vk.swapchain_extent.width,
        .height = (float)vk.swapchain_extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D scissor = vk2d.scissor ? vk2d.scissor_rect
                                    : (VkRect2D){ .extent = vk.swapchain_extent };
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    float ortho_scale[2] = {
        vk2d.ortho_w > 0.0f ? (2.0f / vk2d.ortho_w) : 0.0f,
        vk2d.ortho_h > 0.0f ? (2.0f / vk2d.ortho_h) : 0.0f,
    };
    vkCmdPushConstants(cmd, vk2d.pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT,
                       0, sizeof(ortho_scale), ortho_scale);

    VkDescriptorSet desc = VK_GetTextureDescriptor(vk2d.cur_texnum);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vk2d.pipeline_layout, 0, 1, &desc, 0, NULL);

    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vk2d.vbo[vk.frame_index], &offset);
    vkCmdDraw(cmd, vk2d.batch_verts, 1, vk2d.batch_start, 0);

    vk2d.batch_start += vk2d.batch_verts;
    vk2d.batch_verts = 0;
}

static void emit_quad(float x, float y, float w, float h,
                      float s1, float t1, float s2, float t2,
                      uint32_t color, unsigned texnum)
{
    if (!vk.frame_active || w == 0.0f || h == 0.0f)
        return;

    if (vk2d.batch_verts > 0 && vk2d.cur_texnum != texnum)
        VK_Flush2D();

    if (vk2d.batch_start + vk2d.batch_verts + 6 > MAX_2D_VERTS) {
        VK_Flush2D();
        if (vk2d.batch_start + 6 > MAX_2D_VERTS)
            return;
    }

    vk2d.cur_texnum = texnum;
    vk2d_vert_t *v = &vk2d.vbo_mapped[vk.frame_index][vk2d.batch_start + vk2d.batch_verts];

    float x2 = x + w;
    float y2 = y + h;

    v[0] = (vk2d_vert_t){ x,  y,  s1, t1, color };
    v[1] = (vk2d_vert_t){ x2, y,  s2, t1, color };
    v[2] = (vk2d_vert_t){ x2, y2, s2, t2, color };

    v[3] = (vk2d_vert_t){ x,  y,  s1, t1, color };
    v[4] = (vk2d_vert_t){ x2, y2, s2, t2, color };
    v[5] = (vk2d_vert_t){ x,  y2, s1, t2, color };

    vk2d.batch_verts += 6;
}

void VK_R_ClearColor(void)
{
    vk2d.colors[0].u32 = U32_WHITE;
    vk2d.colors[1].u32 = U32_WHITE;
}

void VK_R_SetAlpha(float alpha)
{
    vk2d.colors[0].u8[3] =
    vk2d.colors[1].u8[3] = (uint8_t)(alpha * 255.0f);
}

void VK_R_SetColor(uint32_t color)
{
    vk2d.colors[0].u32 = color;
    vk2d.colors[1].u8[3] = vk2d.colors[0].u8[3];
}

void VK_R_SetClipRect(const clipRect_t *clip)
{
    VK_Flush2D();

    if (!clip) {
        vk2d.scissor = false;
        return;
    }

    float inv_scale = 1.0f / vk2d.scale;
    int left   = (int)(clip->left * inv_scale);
    int top    = (int)(clip->top * inv_scale);
    int right  = (int)(clip->right * inv_scale);
    int bottom = (int)(clip->bottom * inv_scale);

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > r_config.width) right = r_config.width;
    if (bottom > r_config.height) bottom = r_config.height;

    if (right <= left || bottom <= top) {
        vk2d.scissor = false;
        return;
    }

    vk2d.scissor_rect.offset.x = left;
    vk2d.scissor_rect.offset.y = top;
    vk2d.scissor_rect.extent.width = (uint32_t)(right - left);
    vk2d.scissor_rect.extent.height = (uint32_t)(bottom - top);
    vk2d.scissor = true;
}

static int get_auto_scale(void)
{
    int scale = 1;

    if (r_config.height < r_config.width) {
        if (r_config.height >= 2160)
            scale = 4;
        else if (r_config.height >= 1080)
            scale = 2;
    } else {
        if (r_config.width >= 3840)
            scale = 4;
        else if (r_config.width >= 1920)
            scale = 2;
    }

    if (vid && vid->get_dpi_scale) {
        int min_scale = vid->get_dpi_scale();
        return max(scale, min_scale);
    }

    return scale;
}

float VK_R_ClampScale(cvar_t *var)
{
    if (!var)
        return 1.0f;
    if (var->value)
        return 1.0f / Cvar_ClampValue(var, 1.0f, 10.0f);
    return 1.0f / get_auto_scale();
}

void VK_R_SetScale(float scale)
{
    if (vk2d.scale == scale)
        return;

    VK_Flush2D();
    vk2d.ortho_w = (float)Q_rint(r_config.width * scale);
    vk2d.ortho_h = (float)Q_rint(r_config.height * scale);
    vk2d.scale = scale;
}

void VK_R_DrawStretchPic(int x, int y, int w, int h, qhandle_t pic)
{
    const image_t *image = IMG_ForHandle(pic);
    emit_quad((float)x, (float)y, (float)w, (float)h,
              image->sl, image->tl, image->sh, image->th,
              vk2d.colors[0].u32, image->texnum);
}

void VK_R_DrawKeepAspectPic(int x, int y, int w, int h, qhandle_t pic)
{
    const image_t *image = IMG_ForHandle(pic);
    float scale_w = (float)w;
    float scale_h = (float)h * image->aspect;
    float scale = max(scale_w, scale_h);
    float s = (1.0f - scale_w / scale) * 0.5f;
    float t = (1.0f - scale_h / scale) * 0.5f;

    emit_quad((float)x, (float)y, (float)w, (float)h,
              s, t, 1.0f - s, 1.0f - t,
              vk2d.colors[0].u32, image->texnum);
}

void VK_R_DrawPic(int x, int y, qhandle_t pic)
{
    const image_t *image = IMG_ForHandle(pic);
    emit_quad((float)x, (float)y, (float)image->width, (float)image->height,
              image->sl, image->tl, image->sh, image->th,
              vk2d.colors[0].u32, image->texnum);
}

void VK_R_DrawStretchRaw(int x, int y, int w, int h)
{
    emit_quad((float)x, (float)y, (float)w, (float)h,
              0.0f, 0.0f, 1.0f, 1.0f, U32_WHITE, VK_TEXNUM_RAW);
}

void VK_R_UpdateRawPic(int pic_w, int pic_h, const uint32_t *pic)
{
    VK_UpdateRawTexture(pic_w, pic_h, pic);
}

#define DIV64 (1.0f / 64.0f)

void VK_R_TileClear(int x, int y, int w, int h, qhandle_t pic)
{
    const image_t *image = IMG_ForHandle(pic);
    emit_quad((float)x, (float)y, (float)w, (float)h,
              x * DIV64, y * DIV64, (x + w) * DIV64, (y + h) * DIV64,
              U32_WHITE, image->texnum);
}

void VK_R_DrawFill8(int x, int y, int w, int h, int c)
{
    if (!w || !h)
        return;
    emit_quad((float)x, (float)y, (float)w, (float)h,
              0.0f, 0.0f, 1.0f, 1.0f, d_8to24table[c & 0xff], VK_TEXNUM_WHITE);
}

void VK_R_DrawFill32(int x, int y, int w, int h, uint32_t color)
{
    if (!w || !h)
        return;
    emit_quad((float)x, (float)y, (float)w, (float)h,
              0.0f, 0.0f, 1.0f, 1.0f, color, VK_TEXNUM_WHITE);
}

static inline void draw_char(int x, int y, int w, int h, int flags, int c, const image_t *image)
{
    if ((c & 127) == 32)
        return;

    if (flags & UI_ALTCOLOR)
        c |= 0x80;
    if (flags & UI_XORCOLOR)
        c ^= 0x80;

    float s = (c & 15) * 0.0625f;
    float t = (c >> 4) * 0.0625f;

    if ((flags & UI_DROPSHADOW) && c != 0x83) {
        uint32_t black = vk2d.colors[0].u32 & U32_ALPHA;
        int dx = max(w / CONCHAR_WIDTH, 1);
        emit_quad((float)(x + dx), (float)(y + dx), (float)w, (float)h,
                  s, t, s + 0.0625f, t + 0.0625f, black, image->texnum);
    }

    emit_quad((float)x, (float)y, (float)w, (float)h,
              s, t, s + 0.0625f, t + 0.0625f,
              vk2d.colors[c >> 7].u32, image->texnum);
}

void VK_R_DrawChar(int x, int y, int flags, int ch, qhandle_t font)
{
    draw_char(x, y, CONCHAR_WIDTH, CONCHAR_HEIGHT, flags, ch & 255, IMG_ForHandle(font));
}

int VK_R_DrawString(int x, int y, int flags, size_t maxlen, const char *s, qhandle_t font)
{
    const image_t *image = IMG_ForHandle(font);

    while (maxlen-- && *s) {
        byte c = *s++;
        draw_char(x, y, CONCHAR_WIDTH, CONCHAR_HEIGHT, flags, c, image);
        x += CONCHAR_WIDTH;
    }

    return x;
}

void VK_R_DrawSizedString(int x, int y, int cw, int ch, int flags, const char *s, qhandle_t font)
{
    const image_t *image = IMG_ForHandle(font);

    if (!s || cw < 1 || ch < 1)
        return;

    while (*s) {
        byte c = *s++;
        draw_char(x, y, cw, ch, flags, c, image);
        x += cw;
    }
}
