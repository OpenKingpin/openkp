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
#include "common/cmodel.h"

#include "world_3d_vert_spv.h"
#include "world_3d_frag_spv.h"

#define LM_ATLAS_SIZE 2048

typedef struct {
    float pos[3];
    float uv[2];
    float lm[2];
    float normal[3];
    uint32_t color;
} vk_world_vert_t;

typedef struct {
    mat4_t model;
    uint32_t flags;
    float alpha;
    float scroll[2];
    float light_scale;
} vk_world_pc_t;

typedef struct {
    uint32_t first_index;
    uint32_t index_count;
    unsigned texnum;
    uint32_t surf_flags;
    float alpha;
} vk_face_draw_t;

static struct {
    bsp_t *bsp;
    float world_size;
    unsigned visframe;
    int viewcluster1;
    int viewcluster2;
    visrow_t vis_pvs;

    VkBuffer vbo;
    VkDeviceMemory vbo_mem;
    VkBuffer ibo;
    VkDeviceMemory ibo_mem;

    vk_face_draw_t *faces;
    int num_faces;

    VkPipelineLayout pipeline_layout;
    VkPipeline pipe_opaque;
    VkPipeline pipe_alpha;
    VkPipeline pipe_trans;
    VkPipeline pipe_sky;
    VkRenderPass pipe_rp;

    VkBuffer sky_vbo;
    VkDeviceMemory sky_vbo_mem;
    image_t *sky_images[6];
    char sky_name[MAX_QPATH];
    float sky_rotate;
    bool sky_autorotate;
    vec3_t sky_axis;
} vkw;

static bool ensure_world_pipelines(void)
{
    if (vkw.pipe_opaque && vkw.pipe_rp == vk.hdr_render_pass)
        return true;

    if (vkw.pipe_opaque) { vkDestroyPipeline(vk.device, vkw.pipe_opaque, NULL); vkw.pipe_opaque = VK_NULL_HANDLE; }
    if (vkw.pipe_alpha)  { vkDestroyPipeline(vk.device, vkw.pipe_alpha, NULL);  vkw.pipe_alpha = VK_NULL_HANDLE; }
    if (vkw.pipe_trans)  { vkDestroyPipeline(vk.device, vkw.pipe_trans, NULL);  vkw.pipe_trans = VK_NULL_HANDLE; }
    if (vkw.pipe_sky)    { vkDestroyPipeline(vk.device, vkw.pipe_sky, NULL);    vkw.pipe_sky = VK_NULL_HANDLE; }

    VkShaderModule vert = VK_CreateShaderModule(world_3d_vert_spv, sizeof(world_3d_vert_spv));
    VkShaderModule frag = VK_CreateShaderModule(world_3d_frag_spv, sizeof(world_3d_frag_spv));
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
        .stride = sizeof(vk_world_vert_t),
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };
    VkVertexInputAttributeDescription attrs[5] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(vk_world_vert_t, pos) },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT,    .offset = offsetof(vk_world_vert_t, uv) },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT,    .offset = offsetof(vk_world_vert_t, lm) },
        { .location = 3, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(vk_world_vert_t, normal) },
        { .location = 4, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM,   .offset = offsetof(vk_world_vert_t, color) },
    };
    VkPipelineVertexInputStateCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &bind_desc,
        .vertexAttributeDescriptionCount = 5,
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
        .layout = vkw.pipeline_layout,
        .renderPass = vk.hdr_render_pass,
    };

    bool ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkw.pipe_opaque) == VK_SUCCESS);

    if (ok) {
        msaa.alphaToCoverageEnable = (vk.msaa_samples > VK_SAMPLE_COUNT_1_BIT) ? VK_TRUE : VK_FALSE;
        rast.cullMode = VK_CULL_MODE_NONE;
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkw.pipe_alpha) == VK_SUCCESS);
        msaa.alphaToCoverageEnable = VK_FALSE;
    }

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
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkw.pipe_trans) == VK_SUCCESS);
    }

    if (ok) {
        ds.depthTestEnable = VK_FALSE;
        ds.depthWriteEnable = VK_FALSE;
        blend_att.blendEnable = VK_FALSE;
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &vkw.pipe_sky) == VK_SUCCESS);
    }

    vkDestroyShaderModule(vk.device, vert, NULL);
    vkDestroyShaderModule(vk.device, frag, NULL);

    if (ok)
        vkw.pipe_rp = vk.hdr_render_pass;
    return ok;
}

static bool build_sky_vbo(void)
{
    /* 6 faces * 6 verts = 36 verts, unit cube [-1, 1] */
    static const float s = 512.0f;
    static const struct {
        float x, y, z, u, v;
    } sky_verts[36] = {
        /* +X (ft) */
        {  s, -s,  s, 0, 0 }, {  s,  s,  s, 1, 0 }, {  s,  s, -s, 1, 1 },
        {  s, -s,  s, 0, 0 }, {  s,  s, -s, 1, 1 }, {  s, -s, -s, 0, 1 },
        /* -X (bk) */
        { -s,  s,  s, 0, 0 }, { -s, -s,  s, 1, 0 }, { -s, -s, -s, 1, 1 },
        { -s,  s,  s, 0, 0 }, { -s, -s, -s, 1, 1 }, { -s,  s, -s, 0, 1 },
        /* +Y (lf) */
        {  s,  s,  s, 0, 0 }, { -s,  s,  s, 1, 0 }, { -s,  s, -s, 1, 1 },
        {  s,  s,  s, 0, 0 }, { -s,  s, -s, 1, 1 }, {  s,  s, -s, 0, 1 },
        /* -Y (rt) */
        { -s, -s,  s, 0, 0 }, {  s, -s,  s, 1, 0 }, {  s, -s, -s, 1, 1 },
        { -s, -s,  s, 0, 0 }, {  s, -s, -s, 1, 1 }, { -s, -s, -s, 0, 1 },
        /* +Z (up) */
        { -s,  s,  s, 0, 0 }, {  s,  s,  s, 1, 0 }, {  s, -s,  s, 1, 1 },
        { -s,  s,  s, 0, 0 }, {  s, -s,  s, 1, 1 }, { -s, -s,  s, 0, 1 },
        /* -Z (dn) */
        { -s, -s, -s, 0, 0 }, {  s, -s, -s, 1, 0 }, {  s,  s, -s, 1, 1 },
        { -s, -s, -s, 0, 0 }, {  s,  s, -s, 1, 1 }, { -s,  s, -s, 0, 1 },
    };

    vk_world_vert_t verts[36];
    memset(verts, 0, sizeof(verts));
    for (int i = 0; i < 36; i++) {
        verts[i].pos[0] = sky_verts[i].x;
        verts[i].pos[1] = sky_verts[i].y;
        verts[i].pos[2] = sky_verts[i].z;
        verts[i].uv[0] = sky_verts[i].u;
        verts[i].uv[1] = sky_verts[i].v;
        verts[i].color = U32_WHITE;
    }

    VkDeviceSize size = sizeof(verts);
    if (!VK_CreateBuffer(size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &vkw.sky_vbo, &vkw.sky_vbo_mem))
        return false;

    void *mapped = NULL;
    vkMapMemory(vk.device, vkw.sky_vbo_mem, 0, size, 0, &mapped);
    memcpy(mapped, verts, size);
    vkUnmapMemory(vk.device, vkw.sky_vbo_mem);
    return true;
}

bool VK_InitWorld(void)
{
    memset(&vkw, 0, sizeof(vkw));
    vkw.world_size = 4096.0f;

    VkDescriptorSetLayout set_layouts[3] = {
        vk.tex_set_layout,
        vk.ubo_set_layout,
        vk.tex_set_layout,
    };
    VkPushConstantRange pc_range = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(vk_world_pc_t),
    };
    VkPipelineLayoutCreateInfo plci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 3,
        .pSetLayouts = set_layouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pc_range,
    };
    if (vkCreatePipelineLayout(vk.device, &plci, NULL, &vkw.pipeline_layout) != VK_SUCCESS)
        return false;

    if (!build_sky_vbo())
        return false;

    return true;
}

void VK_FreeWorld(void)
{
    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        if (vkw.vbo) { vkDestroyBuffer(vk.device, vkw.vbo, NULL); vkw.vbo = VK_NULL_HANDLE; }
        if (vkw.vbo_mem) { vkFreeMemory(vk.device, vkw.vbo_mem, NULL); vkw.vbo_mem = VK_NULL_HANDLE; }
        if (vkw.ibo) { vkDestroyBuffer(vk.device, vkw.ibo, NULL); vkw.ibo = VK_NULL_HANDLE; }
        if (vkw.ibo_mem) { vkFreeMemory(vk.device, vkw.ibo_mem, NULL); vkw.ibo_mem = VK_NULL_HANDLE; }
    }

    if (vkw.faces) {
        Z_Free(vkw.faces);
        vkw.faces = NULL;
    }
    vkw.num_faces = 0;

    if (vkw.bsp) {
        BSP_Free(vkw.bsp);
        vkw.bsp = NULL;
    }
}

void VK_ShutdownWorld(void)
{
    VK_FreeWorld();

    if (vk.device) {
        if (vkw.sky_vbo) vkDestroyBuffer(vk.device, vkw.sky_vbo, NULL);
        if (vkw.sky_vbo_mem) vkFreeMemory(vk.device, vkw.sky_vbo_mem, NULL);
        if (vkw.pipe_opaque) vkDestroyPipeline(vk.device, vkw.pipe_opaque, NULL);
        if (vkw.pipe_alpha) vkDestroyPipeline(vk.device, vkw.pipe_alpha, NULL);
        if (vkw.pipe_trans) vkDestroyPipeline(vk.device, vkw.pipe_trans, NULL);
        if (vkw.pipe_sky) vkDestroyPipeline(vk.device, vkw.pipe_sky, NULL);
        if (vkw.pipeline_layout) vkDestroyPipelineLayout(vk.device, vkw.pipeline_layout, NULL);
    }
    memset(&vkw, 0, sizeof(vkw));
}

float VK_WorldSize(void)
{
    return vkw.world_size > 2048.0f ? vkw.world_size : 4096.0f;
}

void VK_R_SetSky(const char *name, float rotate, bool autorotate, const vec3_t axis)
{
    static const char suf[6][3] = { "ft", "bk", "lf", "rt", "up", "dn" };
    char path[MAX_QPATH];

    Q_strlcpy(vkw.sky_name, name ? name : "", sizeof(vkw.sky_name));
    vkw.sky_rotate = rotate;
    vkw.sky_autorotate = autorotate;
    if (axis)
        VectorCopy(axis, vkw.sky_axis);

    for (int i = 0; i < 6; i++) {
        if (vkw.sky_name[0]) {
            Q_concat(path, sizeof(path), "env/", vkw.sky_name, suf[i], ".tga");
            vkw.sky_images[i] = IMG_Find(path, IT_SKY, IF_NONE);
        } else {
            vkw.sky_images[i] = R_NOTEXTURE;
        }
    }
}

static bool upload_device_buffer(const void *data, VkDeviceSize size,
                                 VkBufferUsageFlags usage,
                                 VkBuffer *out_buf, VkDeviceMemory *out_mem)
{
    if (size == 0)
        return true;

    VkBuffer stg_buf = VK_NULL_HANDLE;
    VkDeviceMemory stg_mem = VK_NULL_HANDLE;
    if (!VK_CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &stg_buf, &stg_mem))
        return false;

    void *mapped = NULL;
    vkMapMemory(vk.device, stg_mem, 0, size, 0, &mapped);
    memcpy(mapped, data, size);
    vkUnmapMemory(vk.device, stg_mem);

    if (!VK_CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                         out_buf, out_mem)) {
        vkDestroyBuffer(vk.device, stg_buf, NULL);
        vkFreeMemory(vk.device, stg_mem, NULL);
        return false;
    }

    VkCommandBuffer cmd = VK_BeginSingleTimeCommands();
    VkBufferCopy copy = { .size = size };
    vkCmdCopyBuffer(cmd, stg_buf, *out_buf, 1, &copy);
    VK_EndSingleTimeCommands(cmd);

    vkDestroyBuffer(vk.device, stg_buf, NULL);
    vkFreeMemory(vk.device, stg_mem, NULL);
    return true;
}

void VK_LoadWorld(const char *name)
{
    char buffer[MAX_QPATH];
    bsp_t *bsp = NULL;

    if (!name || !*name)
        return;

    Q_concat(buffer, sizeof(buffer), "maps/", name, ".bsp");
    int ret = BSP_Load(buffer, &bsp);
    if (!bsp) {
        Com_EPrintf("%s: couldn't load %s: %s\n", __func__, buffer, BSP_ErrorString(ret));
        return;
    }

    if (vkw.bsp == bsp) {
        for (int i = 0; i < bsp->numtexinfo; i++)
            bsp->texinfo[i].image->registration_sequence = r_registration_sequence;
        for (int i = 0; i < bsp->numnodes; i++)
            bsp->nodes[i].visframe = 0;
        for (int i = 0; i < bsp->numleafs; i++)
            bsp->leafs[i].visframe = 0;
        vkw.viewcluster1 = -2;
        vkw.viewcluster2 = -2;
        bsp->refcount--;
        return;
    }

    VK_FreeWorld();
    vkw.bsp = bsp;
    vkw.visframe = 1;
    vkw.viewcluster1 = -2;
    vkw.viewcluster2 = -2;

    /* World size for far clip */
    vec3_t size;
    VectorSubtract(bsp->nodes[0].maxs, bsp->nodes[0].mins, size);
    vkw.world_size = max(VectorLength(size), 4096.0f);

    /* Register texinfos */
    for (int i = 0; i < bsp->numtexinfo; i++) {
        mtexinfo_t *info = &bsp->texinfo[i];
        const char *tname = info->name;

        while (*tname == '/' || *tname == '\\')
            tname++;
        if (!Q_strncasecmp(tname, "textures/", 9) || !Q_strncasecmp(tname, "textures\\", 9))
            tname += 9;
        while (*tname == '/' || *tname == '\\')
            tname++;

        if (info->c.flags & (SURF_SKY | SURF_NODRAW)) {
            info->image = R_NOTEXTURE;
        } else {
            imageflags_t iflags = (info->c.flags & SURF_WARP) ? IF_TURBULENT : IF_NONE;
            Q_concat(buffer, sizeof(buffer), "textures/", tname, ".tga");
            info->image = IMG_Find(buffer, IT_WALL, iflags | IF_REPEAT);
        }
    }

    /* Count vertices & indices, and pack lightmaps into 2048x2048 atlas */
    byte *lm_atlas = Z_Malloc(LM_ATLAS_SIZE * LM_ATLAS_SIZE * 4);
    memset(lm_atlas, 255, LM_ATLAS_SIZE * LM_ATLAS_SIZE * 4);
    int lm_x = 1, lm_y = 1, lm_row_h = 0;

    uint32_t total_verts = 0;
    uint32_t total_indices = 0;
    for (int i = 0; i < bsp->numfaces; i++) {
        mface_t *f = &bsp->faces[i];
        if (f->numsurfedges < 3)
            continue;
        total_verts += f->numsurfedges;
        total_indices += (f->numsurfedges - 2) * 3;
    }

    vkw.num_faces = bsp->numfaces;
    vkw.faces = Z_Mallocz(sizeof(vk_face_draw_t) * bsp->numfaces);

    vk_world_vert_t *verts = Z_Malloc(sizeof(vk_world_vert_t) * max(total_verts, 1u));
    uint32_t *indices = Z_Malloc(sizeof(uint32_t) * max(total_indices, 1u));

    uint32_t v_cur = 0;
    uint32_t i_cur = 0;

    for (int i = 0; i < bsp->numfaces; i++) {
        mface_t *f = &bsp->faces[i];
        vk_face_draw_t *fd = &vkw.faces[i];

        if (f->numsurfedges < 3)
            continue;

        int flags = f->texinfo->c.flags;
        if (flags & SURF_ALPHA)
            flags |= SURF_ALPHATEST;
        if (flags & SURF_WNDW33)
            flags |= SURF_TRANS33;
        if (flags & SURF_WNDW66)
            flags |= SURF_TRANS66;

        fd->surf_flags = (uint32_t)flags;
        fd->texnum = f->texinfo->image ? f->texinfo->image->texnum : 0;
        fd->alpha = 1.0f;
        if (flags & SURF_TRANS33)
            fd->alpha = 0.33f;
        else if (flags & SURF_TRANS66)
            fd->alpha = 0.66f;

        /* Pack lightmap if present */
        int pack_x = 0, pack_y = 0;
        int lm_w = f->lm_width;
        int lm_h = f->lm_height;
        bool has_lm = (f->lightmap != NULL && lm_w > 0 && lm_h > 0 &&
                       !(flags & (SURF_SKY | SURF_NODRAW | SURF_WARP | SURF_TRANS33 | SURF_TRANS66)));
        if (has_lm) {
            if (lm_x + lm_w + 1 >= LM_ATLAS_SIZE) {
                lm_x = 1;
                lm_y += lm_row_h + 1;
                lm_row_h = 0;
            }
            if (lm_y + lm_h + 1 < LM_ATLAS_SIZE) {
                pack_x = lm_x;
                pack_y = lm_y;
                lm_x += lm_w + 1;
                if (lm_h > lm_row_h)
                    lm_row_h = lm_h;

                const byte *src = f->lightmap;
                for (int row = 0; row < lm_h; row++) {
                    byte *dst = lm_atlas + ((pack_y + row) * LM_ATLAS_SIZE + pack_x) * 4;
                    for (int col = 0; col < lm_w; col++) {
                        dst[0] = src[0];
                        dst[1] = src[1];
                        dst[2] = src[2];
                        dst[3] = 255;
                        src += 3;
                        dst += 4;
                    }
                }
            } else {
                has_lm = false;
            }
        }

        image_t *img = f->texinfo->image;
        float tex_w = (img && img->width > 0) ? (float)img->width : 64.0f;
        float tex_h = (img && img->height > 0) ? (float)img->height : 64.0f;

        vec3_t normal;
        if (f->drawflags & DSURF_PLANEBACK) {
            VectorNegate(f->plane->normal, normal);
        } else {
            VectorCopy(f->plane->normal, normal);
        }

        uint32_t base_v = v_cur;
        fd->first_index = i_cur;

        for (int e = 0; e < f->numsurfedges; e++) {
            msurfedge_t *se = &f->firstsurfedge[e];
            medge_t *edge = &bsp->edges[se->edge];
            const float *pos = bsp->vertices[edge->v[se->vert]].point;

            float s = DotProduct(pos, f->texinfo->axis[0]) + f->texinfo->offset[0];
            float t = DotProduct(pos, f->texinfo->axis[1]) + f->texinfo->offset[1];

            float lms = 0.0f, lmt = 0.0f;
            if (has_lm) {
                float u_lm = DotProduct(pos, f->lm_axis[0]) + f->lm_offset[0];
                float v_lm = DotProduct(pos, f->lm_axis[1]) + f->lm_offset[1];
                lms = ((float)pack_x + u_lm * f->lm_scale[0] + 0.5f) / (float)LM_ATLAS_SIZE;
                lmt = ((float)pack_y + v_lm * f->lm_scale[1] + 0.5f) / (float)LM_ATLAS_SIZE;
            }

            vk_world_vert_t *wv = &verts[v_cur++];
            VectorCopy(pos, wv->pos);
            wv->uv[0] = s / tex_w;
            wv->uv[1] = t / tex_h;
            wv->lm[0] = lms;
            wv->lm[1] = lmt;
            VectorCopy(normal, wv->normal);
            wv->color = U32_WHITE;
        }

        for (int e = 2; e < f->numsurfedges; e++) {
            indices[i_cur++] = base_v;
            indices[i_cur++] = base_v + (uint32_t)(e - 1);
            indices[i_cur++] = base_v + (uint32_t)e;
        }

        fd->index_count = i_cur - fd->first_index;
    }

    VK_UploadTextureSlot(VK_TEXNUM_LIGHTMAP, LM_ATLAS_SIZE, LM_ATLAS_SIZE, lm_atlas, false, false, false);
    Z_Free(lm_atlas);

    upload_device_buffer(verts, sizeof(vk_world_vert_t) * v_cur,
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vkw.vbo, &vkw.vbo_mem);
    upload_device_buffer(indices, sizeof(uint32_t) * i_cur,
                         VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &vkw.ibo, &vkw.ibo_mem);

    Z_Free(verts);
    Z_Free(indices);
}

void VK_R_LightPoint(const vec3_t origin, vec3_t light)
{
    VectorSet(light, 0.8f, 0.8f, 0.8f);
    if (!vkw.bsp || !vkw.bsp->lightmap)
        return;

    vec3_t end = { origin[0], origin[1], origin[2] - 8192.0f };
    lightpoint_t pt;
    BSP_LightPoint(&pt, origin, end, vkw.bsp->nodes,
                   SURF_SKY | SURF_NODRAW | SURF_WARP | SURF_TRANS_MASK);
    if (!pt.surf || !pt.surf->lightmap)
        return;

    int s = Q_clip(pt.s, 0, max(pt.surf->lm_width - 1, 0));
    int t = Q_clip(pt.t, 0, max(pt.surf->lm_height - 1, 0));
    const byte *lm = pt.surf->lightmap + (t * pt.surf->lm_width + s) * 3;
    light[0] = Q_clipf(lm[0] * (2.0f / 255.0f), 0.0f, 1.0f);
    light[1] = Q_clipf(lm[1] * (2.0f / 255.0f), 0.0f, 1.0f);
    light[2] = Q_clipf(lm[2] * (2.0f / 255.0f), 0.0f, 1.0f);
}

static void draw_skybox(VkCommandBuffer cmd, const refdef_t *fd)
{
    if (!vkw.sky_vbo || !vkw.sky_name[0])
        return;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_sky);

    vk_world_pc_t pc;
    memset(&pc, 0, sizeof(pc));
    static const vec3_t sky_axis[3] = { {1,0,0}, {0,1,0}, {0,0,1} };
    VK_MatrixFromOriginAxis(fd->vieworg, sky_axis, pc.model);
    pc.flags = 4u; /* NOLM */
    pc.alpha = 1.0f;
    pc.light_scale = 1.0f;
    vkCmdPushConstants(cmd, vkw.pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);

    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vkw.sky_vbo, &off);

    VkDescriptorSet lm_desc = VK_GetTextureDescriptor(VK_TEXNUM_WHITE);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkw.pipeline_layout, 2, 1, &lm_desc, 0, NULL);

    for (int i = 0; i < 6; i++) {
        unsigned tex = vkw.sky_images[i] ? vkw.sky_images[i]->texnum : 0;
        if (!tex)
            continue;
        VkDescriptorSet desc = VK_GetTextureDescriptor(tex);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vkw.pipeline_layout, 0, 1, &desc, 0, NULL);
        vkCmdDraw(cmd, 6, 1, (uint32_t)(i * 6), 0);
    }
}

static void mark_leaves(const refdef_t *fd)
{
    const bsp_t *bsp = vkw.bsp;
    if (!bsp || !bsp->vis)
        return;

    const mleaf_t *leaf = BSP_PointLeaf(bsp->nodes, fd->vieworg);
    int cluster1 = leaf->cluster;
    int cluster2 = cluster1;

    vec3_t tmp;
    VectorCopy(fd->vieworg, tmp);
    tmp[2] += (!leaf->contents[0]) ? -16.0f : 16.0f;
    leaf = BSP_PointLeaf(bsp->nodes, tmp);
    if (!(leaf->contents[0] & CONTENTS_SOLID))
        cluster2 = leaf->cluster;

    if (cluster1 != vkw.viewcluster1 || cluster2 != vkw.viewcluster2) {
        vkw.viewcluster1 = cluster1;
        vkw.viewcluster2 = cluster2;

        if (cluster1 != -1) {
            visrow_t vis2;
            BSP_ClusterVis(bsp, &vkw.vis_pvs, cluster1, DVIS_PVS);
            if (cluster1 != cluster2) {
                BSP_ClusterVis(bsp, &vis2, cluster2, DVIS_PVS);
                int longs = VIS_FAST_LONGS(bsp->visrowsize);
                for (int i = 0; i < longs; i++)
                    vkw.vis_pvs.l[i] |= vis2.l[i];
            }
        }
    }

    vkw.visframe++;

    if (cluster1 == -1) {
        for (int i = 0; i < bsp->numfaces; i++)
            bsp->faces[i].drawframe = vkw.visframe;
        return;
    }

    for (int i = 0; i < bsp->numleafs; i++) {
        const mleaf_t *l = &bsp->leafs[i];
        if (l->cluster == -1 || !Q_IsBitSet(vkw.vis_pvs.b, l->cluster))
            continue;
        if (fd->areabits && l->area >= 0 && !Q_IsBitSet(fd->areabits, l->area))
            continue;
        for (int f = 0; f < l->numleaffaces; f++)
            l->firstleafface[f]->drawframe = vkw.visframe;
    }
}

static void draw_face_range(VkCommandBuffer cmd, const refdef_t *rfd,
                            int first_face, int num_faces,
                            const mat4_t model_mat, int pass_mode, bool use_pvs)
{
    VkDescriptorSet lm_desc = VK_GetTextureDescriptor(VK_TEXNUM_LIGHTMAP);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkw.pipeline_layout, 2, 1, &lm_desc, 0, NULL);

    unsigned last_tex = UINT32_MAX;
    bool pvs_active = use_pvs && vkw.bsp->vis != NULL;

    for (int i = 0; i < num_faces; i++) {
        const mface_t *bf = &vkw.bsp->faces[first_face + i];
        if (pvs_active && bf->drawframe != vkw.visframe)
            continue;

        const vk_face_draw_t *fd = &vkw.faces[first_face + i];
        if (fd->index_count == 0)
            continue;
        if (fd->surf_flags & (SURF_SKY | SURF_NODRAW))
            continue;

        bool is_trans = (fd->surf_flags & (SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)) != 0;
        bool is_alpha = !is_trans && (fd->surf_flags & (SURF_ALPHA | SURF_ALPHATEST)) != 0;
        int face_mode = is_trans ? 2 : (is_alpha ? 1 : 0);
        if (face_mode != pass_mode)
            continue;

        if (fd->texnum != last_tex) {
            VkDescriptorSet desc = VK_GetTextureDescriptor(fd->texnum);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    vkw.pipeline_layout, 0, 1, &desc, 0, NULL);
            last_tex = fd->texnum;
        }

        vk_world_pc_t pc;
        memcpy(pc.model, model_mat, sizeof(mat4_t));
        pc.flags = 0;
        if (fd->surf_flags & SURF_WARP)
            pc.flags |= 1u;
        if (fd->surf_flags & (SURF_ALPHA | SURF_ALPHATEST))
            pc.flags |= 2u;
        if (fd->surf_flags & (SURF_WARP | SURF_TRANS33 | SURF_TRANS66))
            pc.flags |= 4u; /* NOLM for warped/trans */
        pc.alpha = fd->alpha;
        pc.scroll[0] = (fd->surf_flags & SURF_FLOWING) ? (-rfd->time * 0.5f) : 0.0f;
        pc.scroll[1] = 0.0f;
        uint8_t st = bf->styles[0];
        pc.light_scale = (rfd->lightstyles && st < MAX_LIGHTSTYLES) ? rfd->lightstyles[st].white : 1.0f;

        vkCmdPushConstants(cmd, vkw.pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pc), &pc);

        vkCmdDrawIndexed(cmd, fd->index_count, 1, fd->first_index, 0, 0);
    }
}

void VK_DrawWorld(const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor)
{
    if (!vkw.bsp || !vkw.vbo || !vkw.ibo || !ensure_world_pipelines())
        return;

    mark_leaves(fd);

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];
    vkCmdSetViewport(cmd, 0, 1, vp);
    vkCmdSetScissor(cmd, 0, 1, scissor);

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkw.pipeline_layout, 1, 1,
                            &vk.scene_ubo_set[vk.frame_index], 0, NULL);

    draw_skybox(cmd, fd);

    if (vkw.bsp->nummodels <= 0)
        return;

    const mmodel_t *world_mod = &vkw.bsp->models[0];
    int first_face = (int)(world_mod->firstface - vkw.bsp->faces);

    mat4_t identity;
    memset(identity, 0, sizeof(identity));
    identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;

    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vkw.vbo, &off);
    vkCmdBindIndexBuffer(cmd, vkw.ibo, 0, VK_INDEX_TYPE_UINT32);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_opaque);
    draw_face_range(cmd, fd, first_face, world_mod->numfaces, identity, 0, true);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_alpha);
    draw_face_range(cmd, fd, first_face, world_mod->numfaces, identity, 1, true);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_trans);
    draw_face_range(cmd, fd, first_face, world_mod->numfaces, identity, 2, true);
}

void VK_DrawBrushModel(const entity_t *ent, const refdef_t *fd, const VkViewport *vp, const VkRect2D *scissor)
{
    if (!vkw.bsp || !vkw.vbo || !vkw.ibo || !ensure_world_pipelines())
        return;

    int idx = ~ent->model;
    if (idx <= 0 || idx >= vkw.bsp->nummodels)
        return;

    const mmodel_t *mod = &vkw.bsp->models[idx];
    int first_face = (int)(mod->firstface - vkw.bsp->faces);

    mat4_t model_mat;
    vec3_t axis[3];
    AnglesToAxis(ent->angles, axis);
    VK_MatrixFromOriginAxis(ent->origin, (const vec3_t *)axis, model_mat);

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];
    vkCmdSetViewport(cmd, 0, 1, vp);
    vkCmdSetScissor(cmd, 0, 1, scissor);

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vkw.pipeline_layout, 1, 1,
                            &vk.scene_ubo_set[vk.frame_index], 0, NULL);

    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vkw.vbo, &off);
    vkCmdBindIndexBuffer(cmd, vkw.ibo, 0, VK_INDEX_TYPE_UINT32);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_opaque);
    draw_face_range(cmd, fd, first_face, mod->numfaces, model_mat, 0, false);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_alpha);
    draw_face_range(cmd, fd, first_face, mod->numfaces, model_mat, 1, false);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkw.pipe_trans);
    draw_face_range(cmd, fd, first_face, mod->numfaces, model_mat, 2, false);
}
