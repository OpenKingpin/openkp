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
#include "common/files.h"
#include "format/md2.h"
#include "format/mdx.h"
#include "format/sp2.h"

#include "model_3d_vert_spv.h"
#include "model_3d_frag_spv.h"

#define MAX_VK_MODELS   512
#define MAX_3D_VERTS    262144

typedef struct {
    float pos[3];
    float uv[2];
    float normal[3];
    uint32_t color;
} vk_model_vert_t;

typedef struct {
    mat4_t model;
    float shade_light[4];
    float light_dir[3];
    uint32_t flags;
} vk_model_pc_t;

typedef struct {
    uint16_t vert_idx;
    float u, v;
    uint8_t sub_obj;
} vk_tri_vert_t;

typedef struct {
    vec3_t pos;
    vec3_t norm;
} vk_frame_vert_t;

typedef enum {
    VK_MOD_FREE = 0,
    VK_MOD_ALIAS,
    VK_MOD_SPRITE,
} vk_mod_type_t;

typedef struct {
    char name[MAX_QPATH];
    unsigned registration_sequence;
    vk_mod_type_t type;

    /* Alias (MD2/MDX) */
    uint32_t num_frames;
    uint32_t num_xyz;
    uint32_t num_tris;
    uint32_t num_skins;
    image_t *skins[MDX_MAX_SKINS];
    vk_tri_vert_t *tri_verts;   /* 3 * num_tris */
    vk_frame_vert_t *frames;    /* num_frames * num_xyz */

    /* Sprite (SP2) */
    uint32_t sp_num_frames;
    struct {
        int width, height;
        int origin_x, origin_y;
        image_t *image;
    } sp_frames[SP2_MAX_FRAMES];
} vk_model_t;

static vk_model_t vk_models[MAX_VK_MODELS];

static struct {
    VkPipelineLayout pipeline_layout;
    VkPipeline pipe_opaque;
    VkPipeline pipe_trans;
    VkPipeline pipe_add;
    VkRenderPass pipe_rp;

    VkBuffer vbo[MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory vbo_mem[MAX_FRAMES_IN_FLIGHT];
    vk_model_vert_t *vbo_mapped[MAX_FRAMES_IN_FLIGHT];
    uint32_t vbo_used;
} vkm;

static bool ensure_model_pipelines(void)
{
    if (vkm.pipe_opaque && vkm.pipe_rp == vk.hdr_render_pass)
        return true;

    if (vkm.pipe_opaque) { vkDestroyPipeline(vk.device, vkm.pipe_opaque, NULL); vkm.pipe_opaque = VK_NULL_HANDLE; }
    if (vkm.pipe_trans)  { vkDestroyPipeline(vk.device, vkm.pipe_trans, NULL);  vkm.pipe_trans = VK_NULL_HANDLE; }
    if (vkm.pipe_add)    { vkDestroyPipeline(vk.device, vkm.pipe_add, NULL);    vkm.pipe_add = VK_NULL_HANDLE; }

    VkShaderModule vert = VK_CreateShaderModule(model_3d_vert_spv, sizeof(model_3d_vert_spv));
    VkShaderModule frag = VK_CreateShaderModule(model_3d_frag_spv, sizeof(model_3d_frag_spv));
    if (!vert || !frag) {
        if (vert) vkDestroyShaderModule(vk.device, vert, NULL);
        if (frag) vkDestroyShaderModule(vk.device, frag, NULL);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main" },
    };

    VkVertexInputBindingDescription bind_desc = {
        .binding = 0,
        .stride = sizeof(vk_model_vert_t),
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };
    VkVertexInputAttributeDescription attrs[4] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(vk_model_vert_t, pos) },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT,    .offset = offsetof(vk_model_vert_t, uv) },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(vk_model_vert_t, normal) },
        { .location = 3, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM,   .offset = offsetof(vk_model_vert_t, color) },
    };
    VkPipelineVertexInputStateCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &bind_desc,
        .vertexAttributeDescriptionCount = 4,
        .pVertexAttributeDescriptions = attrs,
    };
    VkPipelineInputAssemblyStateCreateInfo ia = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkPipelineViewportStateCreateInfo vp = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    VkPipelineRasterizationStateCreateInfo rast = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo msaa = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = vk.msaa_samples,
    };
    VkPipelineDepthStencilStateCreateInfo ds = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
    };
    VkPipelineColorBlendAttachmentState blend_att = {
        .blendEnable = VK_FALSE,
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
        .pVertexInputState = &vi,
        .pInputAssemblyState = &ia,
        .pViewportState = &vp,
        .pRasterizationState = &rast,
        .pMultisampleState = &msaa,
        .pDepthStencilState = &ds,
        .pColorBlendState = &blend,
        .pDynamicState = &dyn,
        .layout = vkm.pipeline_layout,
        .renderPass = vk.hdr_render_pass,
    };

    bool ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkm.pipe_opaque) == VK_SUCCESS);

    if (ok) {
        rast.cullMode = VK_CULL_MODE_NONE;
        ds.depthWriteEnable = VK_FALSE;
        blend_att.blendEnable = VK_TRUE;
        blend_att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_att.colorBlendOp = VK_BLEND_OP_ADD;
        blend_att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_att.alphaBlendOp = VK_BLEND_OP_ADD;
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkm.pipe_trans) == VK_SUCCESS);
    }

    if (ok) {
        blend_att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkm.pipe_add) == VK_SUCCESS);
    }

    vkDestroyShaderModule(vk.device, vert, NULL);
    vkDestroyShaderModule(vk.device, frag, NULL);

    if (ok)
        vkm.pipe_rp = vk.hdr_render_pass;
    return ok;
}

bool VK_InitModels(void)
{
    memset(vk_models, 0, sizeof(vk_models));
    memset(&vkm, 0, sizeof(vkm));

    VkDescriptorSetLayout set_layouts[2] = {
        vk.tex_set_layout,
        vk.ubo_set_layout,
    };
    VkPushConstantRange pc_range = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(vk_model_pc_t),
    };
    VkPipelineLayoutCreateInfo plci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = set_layouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pc_range,
    };
    if (vkCreatePipelineLayout(vk.device, &plci, NULL, &vkm.pipeline_layout) != VK_SUCCESS)
        return false;

    VkDeviceSize buf_size = sizeof(vk_model_vert_t) * MAX_3D_VERTS;
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (!VK_CreateBuffer(buf_size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &vkm.vbo[i], &vkm.vbo_mem[i]))
            return false;
        vkMapMemory(vk.device, vkm.vbo_mem[i], 0, buf_size, 0, (void **)&vkm.vbo_mapped[i]);
    }

    return true;
}

static void free_model(vk_model_t *m)
{
    if (m->tri_verts)
        Z_Free(m->tri_verts);
    if (m->frames)
        Z_Free(m->frames);
    memset(m, 0, sizeof(*m));
}

void VK_FreeUnusedModels(void)
{
    for (int i = 1; i < MAX_VK_MODELS; i++) {
        vk_model_t *m = &vk_models[i];
        if (m->type != VK_MOD_FREE && m->registration_sequence != r_registration_sequence)
            free_model(m);
    }
}

void VK_FreeAllModels(void)
{
    for (int i = 1; i < MAX_VK_MODELS; i++) {
        if (vk_models[i].type != VK_MOD_FREE)
            free_model(&vk_models[i]);
    }
}

void VK_ShutdownModels(void)
{
    VK_FreeAllModels();

    if (vk.device) {
        if (vkm.pipe_opaque) vkDestroyPipeline(vk.device, vkm.pipe_opaque, NULL);
        if (vkm.pipe_trans)  vkDestroyPipeline(vk.device, vkm.pipe_trans, NULL);
        if (vkm.pipe_add)    vkDestroyPipeline(vk.device, vkm.pipe_add, NULL);
        if (vkm.pipeline_layout) vkDestroyPipelineLayout(vk.device, vkm.pipeline_layout, NULL);

        for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            if (vkm.vbo_mapped[i]) vkUnmapMemory(vk.device, vkm.vbo_mem[i]);
            if (vkm.vbo[i]) vkDestroyBuffer(vk.device, vkm.vbo[i], NULL);
            if (vkm.vbo_mem[i]) vkFreeMemory(vk.device, vkm.vbo_mem[i], NULL);
        }
    }
    memset(&vkm, 0, sizeof(vkm));
}

bool VK_IsBrushModel(qhandle_t h)
{
    return h < 0;
}

static bool load_md2(vk_model_t *m, const byte *raw, size_t len)
{
    if (len < sizeof(dmd2header_t))
        return false;

    const dmd2header_t *hdr = (const dmd2header_t *)raw;
    if (LittleLong(hdr->version) != MD2_VERSION)
        return false;

    uint32_t num_skins = LittleLong(hdr->num_skins);
    uint32_t num_xyz = LittleLong(hdr->num_xyz);
    uint32_t num_st = LittleLong(hdr->num_st);
    uint32_t num_tris = LittleLong(hdr->num_tris);
    uint32_t num_frames = LittleLong(hdr->num_frames);
    uint32_t framesize = LittleLong(hdr->framesize);
    float skin_w = (float)max(LittleLong(hdr->skinwidth), 1u);
    float skin_h = (float)max(LittleLong(hdr->skinheight), 1u);

    if (num_xyz == 0 || num_tris == 0 || num_frames == 0)
        return false;

    m->type = VK_MOD_ALIAS;
    m->num_frames = num_frames;
    m->num_xyz = num_xyz;
    m->num_tris = num_tris;
    m->num_skins = min(num_skins, (uint32_t)MDX_MAX_SKINS);

    const char *skin_names = (const char *)(raw + LittleLong(hdr->ofs_skins));
    for (uint32_t i = 0; i < m->num_skins; i++) {
        char sname[MD2_MAX_SKINNAME + 1];
        memcpy(sname, skin_names + i * MD2_MAX_SKINNAME, MD2_MAX_SKINNAME);
        sname[MD2_MAX_SKINNAME] = 0;
        m->skins[i] = sname[0] ? IMG_Find(sname, IT_SKIN, IF_NONE) : R_NOTEXTURE;
    }

    const dmd2stvert_t *st = (const dmd2stvert_t *)(raw + LittleLong(hdr->ofs_st));
    const dmd2triangle_t *tris = (const dmd2triangle_t *)(raw + LittleLong(hdr->ofs_tris));

    m->tri_verts = Z_Malloc(sizeof(vk_tri_vert_t) * num_tris * 3);
    for (uint32_t i = 0; i < num_tris; i++) {
        for (int k = 0; k < 3; k++) {
            uint16_t xyz_idx = LittleShort(tris[i].index_xyz[k]);
            uint16_t st_idx = LittleShort(tris[i].index_st[k]);
            vk_tri_vert_t *tv = &m->tri_verts[i * 3 + k];
            tv->vert_idx = min(xyz_idx, (uint16_t)(num_xyz - 1));
            if (st_idx < num_st) {
                tv->u = (float)(int16_t)LittleShort(st[st_idx].s) / skin_w;
                tv->v = (float)(int16_t)LittleShort(st[st_idx].t) / skin_h;
            } else {
                tv->u = tv->v = 0.0f;
            }
            tv->sub_obj = 0;
        }
    }

    m->frames = Z_Malloc(sizeof(vk_frame_vert_t) * num_frames * num_xyz);
    uint32_t ofs_frames = LittleLong(hdr->ofs_frames);
    for (uint32_t f = 0; f < num_frames; f++) {
        const dmd2frame_t *df = (const dmd2frame_t *)(raw + ofs_frames + f * framesize);
        float sx = LittleFloat(df->scale[0]);
        float sy = LittleFloat(df->scale[1]);
        float sz = LittleFloat(df->scale[2]);
        float tx = LittleFloat(df->translate[0]);
        float ty = LittleFloat(df->translate[1]);
        float tz = LittleFloat(df->translate[2]);

        vk_frame_vert_t *dst = &m->frames[f * num_xyz];
        for (uint32_t v = 0; v < num_xyz; v++) {
            dst[v].pos[0] = df->verts[v].v[0] * sx + tx;
            dst[v].pos[1] = df->verts[v].v[1] * sy + ty;
            dst[v].pos[2] = df->verts[v].v[2] * sz + tz;
            uint8_t ni = df->verts[v].lightnormalindex;
            if (ni < NUMVERTEXNORMALS)
                VectorCopy(bytedirs[ni], dst[v].norm);
            else
                VectorSet(dst[v].norm, 0.0f, 0.0f, 1.0f);
        }
    }

    return true;
}

static bool load_mdx(vk_model_t *m, const byte *raw, size_t len)
{
    if (len < sizeof(dmdxheader_t))
        return false;

    const dmdxheader_t *hdr = (const dmdxheader_t *)raw;
    if (LittleLong(hdr->version) != MDX_VERSION)
        return false;

    uint32_t num_skins = LittleLong(hdr->num_skins);
    uint32_t num_xyz = LittleLong(hdr->num_xyz);
    uint32_t num_glcmds = LittleLong(hdr->num_glcmds);
    uint32_t num_frames = LittleLong(hdr->num_frames);
    uint32_t framesize = LittleLong(hdr->framesize);

    if (num_xyz == 0 || num_glcmds == 0 || num_frames == 0)
        return false;

    /* Count triangles from MDX glcmds stream */
    const int32_t *glcmds = (const int32_t *)(raw + LittleLong(hdr->ofs_glcmds));
    uint32_t tri_count = 0;
    const int32_t *p = glcmds;
    const int32_t *end = glcmds + num_glcmds;
    while (p < end) {
        int32_t count = LittleLong(*p++);
        if (count == 0)
            break;
        p++; /* sub_object_id */
        int n = abs(count);
        if (n >= 3)
            tri_count += (uint32_t)(n - 2);
        p += n * 3;
    }

    if (tri_count == 0)
        return false;

    m->type = VK_MOD_ALIAS;
    m->num_frames = num_frames;
    m->num_xyz = num_xyz;
    m->num_tris = tri_count;
    m->num_skins = min(num_skins, (uint32_t)MDX_MAX_SKINS);

    const char *skin_names = (const char *)(raw + LittleLong(hdr->ofs_skins));
    for (uint32_t i = 0; i < m->num_skins; i++) {
        char sname[MDX_MAX_SKINNAME + 1];
        memcpy(sname, skin_names + i * MDX_MAX_SKINNAME, MDX_MAX_SKINNAME);
        sname[MDX_MAX_SKINNAME] = 0;
        m->skins[i] = sname[0] ? IMG_Find(sname, IT_SKIN, IF_NONE) : R_NOTEXTURE;
    }

    m->tri_verts = Z_Malloc(sizeof(vk_tri_vert_t) * tri_count * 3);
    uint32_t out_tri = 0;
    p = glcmds;
    while (p < end && out_tri < tri_count) {
        int32_t count = LittleLong(*p++);
        if (count == 0)
            break;
        uint8_t sub_obj = (uint8_t)LittleLong(*p++);
        bool is_fan = (count < 0);
        int n = abs(count);

        vk_tri_vert_t strip[3];
        for (int i = 0; i < n; i++) {
            float u = LittleFloat(*(const float *)p++);
            float v = LittleFloat(*(const float *)p++);
            uint32_t idx = (uint32_t)LittleLong(*p++);
            vk_tri_vert_t cur = {
                .vert_idx = (uint16_t)min(idx, num_xyz - 1),
                .u = u,
                .v = v,
                .sub_obj = sub_obj,
            };
            if (i < 3) {
                strip[i] = cur;
                if (i == 2) {
                    m->tri_verts[out_tri * 3 + 0] = strip[0];
                    m->tri_verts[out_tri * 3 + 1] = strip[1];
                    m->tri_verts[out_tri * 3 + 2] = strip[2];
                    out_tri++;
                }
            } else if (is_fan) {
                strip[1] = strip[2];
                strip[2] = cur;
                m->tri_verts[out_tri * 3 + 0] = strip[0];
                m->tri_verts[out_tri * 3 + 1] = strip[1];
                m->tri_verts[out_tri * 3 + 2] = strip[2];
                out_tri++;
            } else {
                if (i & 1) {
                    strip[0] = strip[2];
                } else {
                    strip[1] = strip[2];
                }
                strip[2] = cur;
                m->tri_verts[out_tri * 3 + 0] = strip[0];
                m->tri_verts[out_tri * 3 + 1] = strip[1];
                m->tri_verts[out_tri * 3 + 2] = strip[2];
                out_tri++;
            }
        }
    }
    m->num_tris = out_tri;

    m->frames = Z_Malloc(sizeof(vk_frame_vert_t) * num_frames * num_xyz);
    uint32_t ofs_frames = LittleLong(hdr->ofs_frames);
    for (uint32_t f = 0; f < num_frames; f++) {
        const dmd2frame_t *df = (const dmd2frame_t *)(raw + ofs_frames + f * framesize);
        float sx = LittleFloat(df->scale[0]);
        float sy = LittleFloat(df->scale[1]);
        float sz = LittleFloat(df->scale[2]);
        float tx = LittleFloat(df->translate[0]);
        float ty = LittleFloat(df->translate[1]);
        float tz = LittleFloat(df->translate[2]);

        vk_frame_vert_t *dst = &m->frames[f * num_xyz];
        for (uint32_t v = 0; v < num_xyz; v++) {
            dst[v].pos[0] = df->verts[v].v[0] * sx + tx;
            dst[v].pos[1] = df->verts[v].v[1] * sy + ty;
            dst[v].pos[2] = df->verts[v].v[2] * sz + tz;
            uint8_t ni = df->verts[v].lightnormalindex;
            if (ni < NUMVERTEXNORMALS)
                VectorCopy(bytedirs[ni], dst[v].norm);
            else
                VectorSet(dst[v].norm, 0.0f, 0.0f, 1.0f);
        }
    }

    return true;
}

static bool load_sp2(vk_model_t *m, const byte *raw, size_t len)
{
    if (len < sizeof(dsp2header_t))
        return false;

    const dsp2header_t *hdr = (const dsp2header_t *)raw;
    if (LittleLong(hdr->version) != SP2_VERSION)
        return false;

    uint32_t n = min(LittleLong(hdr->numframes), (uint32_t)SP2_MAX_FRAMES);
    m->type = VK_MOD_SPRITE;
    m->sp_num_frames = n;

    const dsp2frame_t *frames = (const dsp2frame_t *)(hdr + 1);
    for (uint32_t i = 0; i < n; i++) {
        m->sp_frames[i].width = (int)LittleLong(frames[i].width);
        m->sp_frames[i].height = (int)LittleLong(frames[i].height);
        m->sp_frames[i].origin_x = (int)LittleLong(frames[i].origin_x);
        m->sp_frames[i].origin_y = (int)LittleLong(frames[i].origin_y);
        m->sp_frames[i].image = IMG_Find(frames[i].name, IT_SPRITE, IF_NONE);
    }

    return true;
}

qhandle_t VK_R_RegisterModel(const char *name)
{
    if (!name || !name[0])
        return 0;

    if (name[0] == '*') {
        int idx = atoi(name + 1);
        return idx > 0 ? ~idx : 0;
    }

    vk_model_t *free_slot = NULL;
    for (int i = 1; i < MAX_VK_MODELS; i++) {
        vk_model_t *m = &vk_models[i];
        if (m->type == VK_MOD_FREE) {
            if (!free_slot)
                free_slot = m;
            continue;
        }
        if (!FS_pathcmp(m->name, name)) {
            m->registration_sequence = r_registration_sequence;
            if (m->type == VK_MOD_ALIAS) {
                for (uint32_t j = 0; j < m->num_skins; j++) {
                    if (m->skins[j])
                        m->skins[j]->registration_sequence = r_registration_sequence;
                }
            } else if (m->type == VK_MOD_SPRITE) {
                for (uint32_t j = 0; j < m->sp_num_frames; j++) {
                    if (m->sp_frames[j].image)
                        m->sp_frames[j].image->registration_sequence = r_registration_sequence;
                }
            }
            return (qhandle_t)i;
        }
    }

    if (!free_slot)
        return 0;

    byte *raw = NULL;
    int len = FS_LoadFile(name, (void **)&raw);
    if (!raw || len < 4) {
        if (raw) FS_FreeFile(raw);
        return 0;
    }

    uint32_t ident = LittleLong(*(const uint32_t *)raw);
    bool ok = false;
    if (ident == MD2_IDENT)
        ok = load_md2(free_slot, raw, (size_t)len);
    else if (ident == MDX_IDENT)
        ok = load_mdx(free_slot, raw, (size_t)len);
    else if (ident == SP2_IDENT)
        ok = load_sp2(free_slot, raw, (size_t)len);

    FS_FreeFile(raw);

    if (!ok) {
        free_model(free_slot);
        return 0;
    }

    Q_strlcpy(free_slot->name, name, sizeof(free_slot->name));
    free_slot->registration_sequence = r_registration_sequence;
    return (qhandle_t)(free_slot - vk_models);
}

static vk_model_vert_t *alloc_3d_verts(uint32_t count, uint32_t *out_first)
{
    if (vkm.vbo_used + count > MAX_3D_VERTS)
        return NULL;

    *out_first = vkm.vbo_used;
    vk_model_vert_t *ptr = &vkm.vbo_mapped[vk.frame_index][vkm.vbo_used];
    vkm.vbo_used += count;
    return ptr;
}

static void draw_alias_entity(VkCommandBuffer cmd, const entity_t *ent,
                              const vk_model_t *m, const VkViewport *vp)
{
    uint32_t frame = ent->frame % m->num_frames;
    uint32_t oldframe = ent->oldframe % m->num_frames;
    float backlerp = ent->backlerp;
    float frontlerp = 1.0f - backlerp;

    const vk_frame_vert_t *f_cur = &m->frames[frame * m->num_xyz];
    const vk_frame_vert_t *f_old = &m->frames[oldframe * m->num_xyz];

    uint32_t first_vert = 0;
    vk_model_vert_t *dst = alloc_3d_verts(m->num_tris * 3, &first_vert);
    if (!dst)
        return;

    uint32_t draw_verts = 0;
    for (uint32_t t = 0; t < m->num_tris; t++) {
        const vk_tri_vert_t *tv = &m->tri_verts[t * 3];
        if (ent->hidden_parts && (ent->hidden_parts & (1u << tv[0].sub_obj)))
            continue;

        for (int k = 0; k < 3; k++) {
            const vk_tri_vert_t *tk = &tv[k];
            const vk_frame_vert_t *vc = &f_cur[tk->vert_idx];
            const vk_frame_vert_t *vo = &f_old[tk->vert_idx];

            vk_model_vert_t *ov = &dst[draw_verts++];
            ov->pos[0] = vc->pos[0] * frontlerp + vo->pos[0] * backlerp;
            ov->pos[1] = vc->pos[1] * frontlerp + vo->pos[1] * backlerp;
            ov->pos[2] = vc->pos[2] * frontlerp + vo->pos[2] * backlerp;
            ov->uv[0] = tk->u;
            ov->uv[1] = tk->v;
            ov->normal[0] = vc->norm[0] * frontlerp + vo->norm[0] * backlerp;
            ov->normal[1] = vc->norm[1] * frontlerp + vo->norm[1] * backlerp;
            ov->normal[2] = vc->norm[2] * frontlerp + vo->norm[2] * backlerp;
            ov->color = U32_WHITE;
        }
    }

    if (draw_verts == 0)
        return;

    VkViewport ent_vp = *vp;
    if (ent->flags & RF_DEPTHHACK) {
        ent_vp.minDepth = 0.0f;
        ent_vp.maxDepth = 0.3f;
    }
    vkCmdSetViewport(cmd, 0, 1, &ent_vp);

    bool trans = (ent->flags & RF_TRANSLUCENT) != 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      trans ? vkm.pipe_trans : vkm.pipe_opaque);

    unsigned texnum = VK_TEXNUM_WHITE;
    if (ent->skin) {
        texnum = IMG_ForHandle(ent->skin)->texnum;
    } else if (m->num_skins > 0) {
        uint32_t sk = (ent->skinnum >= 0 && (uint32_t)ent->skinnum < m->num_skins) ? (uint32_t)ent->skinnum : 0;
        if (m->skins[sk])
            texnum = m->skins[sk]->texnum;
    }

    VkDescriptorSet desc = VK_GetTextureDescriptor(texnum);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkm.pipeline_layout, 0, 1, &desc, 0, NULL);

    vec3_t angles;
    VectorCopy(ent->angles, angles);
    angles[PITCH] = -angles[PITCH];

    vec3_t axis[3];
    AnglesToAxis(angles, axis);
    if (ent->scale > 0.0f && ent->scale != 1.0f) {
        VectorScale(axis[0], ent->scale, axis[0]);
        VectorScale(axis[1], ent->scale, axis[1]);
        VectorScale(axis[2], ent->scale, axis[2]);
    }

    vk_model_pc_t pc;
    VK_MatrixFromOriginAxis(ent->origin, (const vec3_t *)axis, pc.model);

    vec3_t shade = { 0.8f, 0.8f, 0.8f };
    if (ent->flags & RF_SHELL_MASK) {
        VectorClear(shade);
        if (ent->flags & RF_SHELL_RED)
            shade[0] += 1.0f;
        if (ent->flags & RF_SHELL_GREEN)
            shade[1] += 1.0f;
        if (ent->flags & RF_SHELL_BLUE)
            shade[2] += 1.0f;
    } else if (ent->flags & RF_FULLBRIGHT) {
        VectorSet(shade, 1.0f, 1.0f, 1.0f);
    } else {
        VK_R_LightPoint(ent->origin, shade);
        if (ent->flags & RF_MINLIGHT) {
            for (int c = 0; c < 3; c++)
                if (shade[c] < 0.25f) shade[c] = 0.25f;
        }
    }

    pc.shade_light[0] = shade[0];
    pc.shade_light[1] = shade[1];
    pc.shade_light[2] = shade[2];
    pc.shade_light[3] = trans ? ent->alpha : 1.0f;
    pc.light_dir[0] = 0.4f;
    pc.light_dir[1] = 0.4f;
    pc.light_dir[2] = 0.8f;
    pc.flags = (ent->flags & RF_FULLBRIGHT) ? 2u : 0u;

    vkCmdPushConstants(cmd, vkm.pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, draw_verts, 1, first_vert, 0);
}

static void emit_fx_quad(VkCommandBuffer cmd, const vec3_t p0, const vec3_t p1,
                         const vec3_t p2, const vec3_t p3,
                         float u0, float v0, float u1, float v1,
                         uint32_t color, unsigned texnum, bool additive)
{
    uint32_t first_vert = 0;
    vk_model_vert_t *v = alloc_3d_verts(6, &first_vert);
    if (!v)
        return;

    v[0] = (vk_model_vert_t){ {p0[0], p0[1], p0[2]}, {u0, v0}, {0,0,1}, color };
    v[1] = (vk_model_vert_t){ {p1[0], p1[1], p1[2]}, {u1, v0}, {0,0,1}, color };
    v[2] = (vk_model_vert_t){ {p2[0], p2[1], p2[2]}, {u1, v1}, {0,0,1}, color };
    v[3] = (vk_model_vert_t){ {p0[0], p0[1], p0[2]}, {u0, v0}, {0,0,1}, color };
    v[4] = (vk_model_vert_t){ {p2[0], p2[1], p2[2]}, {u1, v1}, {0,0,1}, color };
    v[5] = (vk_model_vert_t){ {p3[0], p3[1], p3[2]}, {u0, v1}, {0,0,1}, color };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      additive ? vkm.pipe_add : vkm.pipe_trans);

    VkDescriptorSet desc = VK_GetTextureDescriptor(texnum);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkm.pipeline_layout, 0, 1, &desc, 0, NULL);

    vk_model_pc_t pc;
    memset(&pc, 0, sizeof(pc));
    pc.model[0] = pc.model[5] = pc.model[10] = pc.model[15] = 1.0f;
    pc.shade_light[0] = pc.shade_light[1] = pc.shade_light[2] = pc.shade_light[3] = 1.0f;
    pc.flags = 2u; /* Fullbright / FX */

    vkCmdPushConstants(cmd, vkm.pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, 1, first_vert, 0);
}

void VK_DrawEntitiesAndFX(const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor)
{
    if (!ensure_model_pipelines())
        return;

    vkm.vbo_used = 0;

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];
    vkCmdSetViewport(cmd, 0, 1, vp);
    vkCmdSetScissor(cmd, 0, 1, scissor);

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkm.pipeline_layout, 1, 1,
                            &vk.scene_ubo_set[vk.frame_index], 0, NULL);

    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vkm.vbo[vk.frame_index], &off);

    vec3_t v_fwd, v_right, v_up;
    AngleVectors(fd->viewangles, v_fwd, v_right, v_up);

    for (int i = 0; i < fd->num_entities; i++) {
        const entity_t *e = &fd->entities[i];

        if (e->flags & RF_VIEWERMODEL)
            continue;

        if (e->flags & RF_BEAM) {
            vec3_t dir, perp, p0, p1, p2, p3;
            VectorSubtract(e->oldorigin, e->origin, dir);
            vec3_t view_dir;
            VectorSubtract(e->origin, fd->vieworg, view_dir);
            CrossProduct(dir, view_dir, perp);
            VectorNormalize(perp);
            float r = (e->frame > 0 ? (float)e->frame : 4.0f) * 0.5f;
            VectorScale(perp, r, perp);

            VectorAdd(e->origin, perp, p0);
            VectorAdd(e->oldorigin, perp, p1);
            VectorSubtract(e->oldorigin, perp, p2);
            VectorSubtract(e->origin, perp, p3);

            color_t col = e->rgba;
            if (e->skinnum >= 0)
                col.u32 = d_8to24table[e->skinnum & 0xff];
            col.u8[3] = (e->flags & RF_TRANSLUCENT) ? (uint8_t)(e->alpha * 255.0f) : 255;

            emit_fx_quad(cmd, p0, p1, p2, p3, 0, 0, 1, 1, col.u32, VK_TEXNUM_WHITE, true);
            continue;
        }

        if (e->flags & RF_KP_FX_SPRITE) {
            const image_t *img = IMG_ForHandle(e->skin);
            float alpha = (e->flags & RF_TRANSLUCENT) ? e->alpha : 1.0f;
            if (!img || img == R_NOTEXTURE || alpha <= 0.0f)
                continue;

            float hw = (e->scale > 0.0f ? e->scale : 16.0f) * 0.5f;
            float hh = (e->oldorigin[0] > 0.0f ? e->oldorigin[0] : hw * 2.0f) * 0.5f;
            float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
            if (e->flags & RF_KP_SHEET_4X4) {
                unsigned cell = e->frame & 15;
                u0 = (float)(cell & 3) * 0.25f;
                u1 = u0 + 0.25f;
                v0 = (float)(cell >> 2) * 0.25f;
                v1 = v0 + 0.25f;
            }

            vec3_t left_v, right_v, down_v, up_v;
            if (e->flags & RF_KP_ORIENTED_QUAD) {
                vec3_t f, r, u;
                AngleVectors(e->angles, f, r, u);
                VectorScale(f, -hw, left_v);
                VectorScale(f,  hw, right_v);
                VectorScale(u, -hh, down_v);
                VectorScale(u,  hh, up_v);
            } else {
                VectorScale(v_right, -hw, left_v);
                VectorScale(v_right,  hw, right_v);
                VectorScale(v_up,    -hh, down_v);
                VectorScale(v_up,     hh, up_v);
            }

            vec3_t p0, p1, p2, p3;
            VectorAdd(e->origin, left_v, p0);  VectorAdd(p0, up_v, p0);
            VectorAdd(e->origin, right_v, p1); VectorAdd(p1, up_v, p1);
            VectorAdd(e->origin, right_v, p2); VectorAdd(p2, down_v, p2);
            VectorAdd(e->origin, left_v, p3);  VectorAdd(p3, down_v, p3);

            color_t col = { .u32 = U32_WHITE };
            col.u8[3] = (uint8_t)(Q_clipf(alpha, 0.0f, 1.0f) * 255.0f);
            emit_fx_quad(cmd, p0, p1, p2, p3, u0, v0, u1, v1, col.u32,
                         img->texnum, (e->flags & RF_KP_ADDITIVE) != 0);
            continue;
        }

        if (e->flags & RF_KP_SURFACE_DECAL) {
            const image_t *img = IMG_ForHandle(e->skin);
            if (!img || img == R_NOTEXTURE)
                continue;
            float r = e->scale > 0.0f ? e->scale : 8.0f;
            vec3_t n, t1, t2, p0, p1, p2, p3;
            AngleVectors(e->angles, n, t1, t2);
            VectorScale(t1, r, t1);
            VectorScale(t2, r, t2);
            VectorSubtract(e->origin, t1, p0); VectorAdd(p0, t2, p0);
            VectorAdd(e->origin, t1, p1);      VectorAdd(p1, t2, p1);
            VectorAdd(e->origin, t1, p2);      VectorSubtract(p2, t2, p2);
            VectorSubtract(e->origin, t1, p3); VectorSubtract(p3, t2, p3);

            color_t col = e->rgba;
            if (!col.u32) col.u32 = U32_WHITE;
            emit_fx_quad(cmd, p0, p1, p2, p3, 0, 0, 1, 1, col.u32, img->texnum, false);
            continue;
        }

        if (!e->model)
            continue;

        if (VK_IsBrushModel(e->model)) {
            VK_DrawBrushModel(e, fd, vp, scissor);
            /* Restore model vertex buffer & viewport after brush model */
            vkCmdSetViewport(cmd, 0, 1, vp);
            vkCmdSetScissor(cmd, 0, 1, scissor);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    vkm.pipeline_layout, 1, 1,
                                    &vk.scene_ubo_set[vk.frame_index], 0, NULL);
            vkCmdBindVertexBuffers(cmd, 0, 1, &vkm.vbo[vk.frame_index], &off);
            continue;
        }

        if (e->model < 1 || e->model >= MAX_VK_MODELS)
            continue;

        const vk_model_t *m = &vk_models[e->model];
        if (m->type == VK_MOD_ALIAS) {
            draw_alias_entity(cmd, e, m, vp);
        } else if (m->type == VK_MOD_SPRITE && m->sp_num_frames > 0) {
            uint32_t sf = e->frame % m->sp_num_frames;
            const image_t *img = m->sp_frames[sf].image;
            if (img && img->texnum) {
                float w = (float)m->sp_frames[sf].width;
                float h = (float)m->sp_frames[sf].height;
                float ox = (float)m->sp_frames[sf].origin_x;
                float oy = (float)m->sp_frames[sf].origin_y;
                vec3_t left_v, right_v, down_v, up_v, p0, p1, p2, p3;
                VectorScale(v_right, -ox, left_v);
                VectorScale(v_right, w - ox, right_v);
                VectorScale(v_up, oy - h, down_v);
                VectorScale(v_up, oy, up_v);
                VectorAdd(e->origin, left_v, p0);  VectorAdd(p0, up_v, p0);
                VectorAdd(e->origin, right_v, p1); VectorAdd(p1, up_v, p1);
                VectorAdd(e->origin, right_v, p2); VectorAdd(p2, down_v, p2);
                VectorAdd(e->origin, left_v, p3);  VectorAdd(p3, down_v, p3);
                emit_fx_quad(cmd, p0, p1, p2, p3, 0, 0, 1, 1, U32_WHITE, img->texnum, false);
            }
        }
    }

    /* Batch particles */
    if (fd->num_particles > 0) {
        vkCmdSetViewport(cmd, 0, 1, vp);
        uint32_t max_p = min((uint32_t)fd->num_particles, (MAX_3D_VERTS - vkm.vbo_used) / 6);
        if (max_p > 0) {
            uint32_t first_vert = 0;
            vk_model_vert_t *v = alloc_3d_verts(max_p * 6, &first_vert);
            if (v) {
                for (uint32_t i = 0; i < max_p; i++) {
                    const particle_t *p = &fd->particles[i];
                    float s = p->scale > 0.0f ? p->scale : 1.5f;
                    vec3_t r, u, p0, p1, p2, p3;
                    VectorScale(v_right, s, r);
                    VectorScale(v_up, s, u);
                    VectorSubtract(p->origin, r, p0); VectorAdd(p0, u, p0);
                    VectorAdd(p->origin, r, p1);      VectorAdd(p1, u, p1);
                    VectorAdd(p->origin, r, p2);      VectorSubtract(p2, u, p2);
                    VectorSubtract(p->origin, r, p3); VectorSubtract(p3, u, p3);

                    color_t col = (p->color == -1) ? p->rgba : (color_t){ .u32 = d_8to24table[p->color & 0xff] };
                    col.u8[3] = (uint8_t)(Q_clipf(p->alpha, 0.0f, 1.0f) * 255.0f);

                    v[0] = (vk_model_vert_t){ {p0[0], p0[1], p0[2]}, {0, 0}, {0,0,1}, col.u32 };
                    v[1] = (vk_model_vert_t){ {p1[0], p1[1], p1[2]}, {1, 0}, {0,0,1}, col.u32 };
                    v[2] = (vk_model_vert_t){ {p2[0], p2[1], p2[2]}, {1, 1}, {0,0,1}, col.u32 };
                    v[3] = (vk_model_vert_t){ {p0[0], p0[1], p0[2]}, {0, 0}, {0,0,1}, col.u32 };
                    v[4] = (vk_model_vert_t){ {p2[0], p2[1], p2[2]}, {1, 1}, {0,0,1}, col.u32 };
                    v[5] = (vk_model_vert_t){ {p3[0], p3[1], p3[2]}, {0, 1}, {0,0,1}, col.u32 };
                    v += 6;
                }

                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkm.pipe_trans);
                VkDescriptorSet desc = VK_GetTextureDescriptor(VK_TEXNUM_WHITE);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        vkm.pipeline_layout, 0, 1, &desc, 0, NULL);

                vk_model_pc_t pc;
                memset(&pc, 0, sizeof(pc));
                pc.model[0] = pc.model[5] = pc.model[10] = pc.model[15] = 1.0f;
                pc.shade_light[0] = pc.shade_light[1] = pc.shade_light[2] = pc.shade_light[3] = 1.0f;
                pc.flags = 2u;
                vkCmdPushConstants(cmd, vkm.pipeline_layout,
                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(pc), &pc);
                vkCmdDraw(cmd, max_p * 6, 1, first_vert, 0);
            }
        }
    }
}
