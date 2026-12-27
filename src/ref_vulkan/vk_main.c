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

#include "post_vert_spv.h"
#include "bloom_blur_frag_spv.h"
#include "post_frag_spv.h"

vk_ctx_t vk;

static cvar_t *vk_validation;
static cvar_t *vk_vsync;
static cvar_t *vk_msaa;
static cvar_t *vk_bloom;
static cvar_t *vk_bloom_intensity;
static cvar_t *vk_bloom_threshold;
static cvar_t *vk_fxaa;
static cvar_t *vk_gamma;

static VkPipelineLayout bloom_pipe_layout;
static VkPipeline bloom_pipeline;
static VkPipelineLayout post_pipe_layout;
static VkPipeline post_pipeline;
static VkRenderPass post_pipe_rp;

typedef struct {
    float texel_size[2];
    int32_t horizontal;
    float threshold;
} bloom_pc_t;

typedef struct {
    float texel_size[2];
    float time;
    float gamma;
    float bloom_intensity;
    uint32_t flags;
} post_pc_t;

static void swapchain_cvar_changed(cvar_t *self)
{
    vk.swapchain_dirty = true;
}

uint32_t VK_FindMemoryType(uint32_t type_filter, VkMemoryPropertyFlags properties)
{
    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(vk.physical_device, &mem_props);

    for (uint32_t i = 0; i < mem_props.memoryTypeCount; i++) {
        if ((type_filter & (1u << i)) &&
            (mem_props.memoryTypes[i].propertyFlags & properties) == properties)
            return i;
    }

    return UINT32_MAX;
}

bool VK_CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                     VkMemoryPropertyFlags properties,
                     VkBuffer *buffer, VkDeviceMemory *memory)
{
    VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (vkCreateBuffer(vk.device, &bci, NULL, buffer) != VK_SUCCESS)
        return false;

    VkMemoryRequirements mem_req;
    vkGetBufferMemoryRequirements(vk.device, *buffer, &mem_req);
    uint32_t mem_type = VK_FindMemoryType(mem_req.memoryTypeBits, properties);
    if (mem_type == UINT32_MAX) {
        vkDestroyBuffer(vk.device, *buffer, NULL);
        *buffer = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_req.size,
        .memoryTypeIndex = mem_type,
    };
    if (vkAllocateMemory(vk.device, &mai, NULL, memory) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, *buffer, NULL);
        *buffer = VK_NULL_HANDLE;
        return false;
    }

    vkBindBufferMemory(vk.device, *buffer, *memory, 0);
    return true;
}

static bool create_offscreen_image(uint32_t width, uint32_t height, VkFormat format,
                                   VkSampleCountFlagBits samples,
                                   VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                   VkImage *out_img, VkDeviceMemory *out_mem, VkImageView *out_view)
{
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk.device, &ici, NULL, out_img) != VK_SUCCESS)
        return false;

    VkMemoryRequirements mem_req;
    vkGetImageMemoryRequirements(vk.device, *out_img, &mem_req);
    uint32_t mem_type = VK_FindMemoryType(mem_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_type == UINT32_MAX)
        return false;

    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_req.size,
        .memoryTypeIndex = mem_type,
    };
    if (vkAllocateMemory(vk.device, &mai, NULL, out_mem) != VK_SUCCESS)
        return false;
    vkBindImageMemory(vk.device, *out_img, *out_mem, 0);

    VkImageViewCreateInfo ivci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = *out_img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = { aspect, 0, 1, 0, 1 },
    };
    return vkCreateImageView(vk.device, &ivci, NULL, out_view) == VK_SUCCESS;
}

static VkDescriptorSet alloc_image_desc(VkImageView view, VkSampler sampler)
{
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo dsai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk.tex_desc_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &vk.tex_set_layout,
    };
    if (vkAllocateDescriptorSets(vk.device, &dsai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;

    VkDescriptorImageInfo dii = {
        .sampler = sampler,
        .imageView = view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet wds = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &dii,
    };
    vkUpdateDescriptorSets(vk.device, 1, &wds, 0, NULL);
    return set;
}

VkCommandBuffer VK_BeginSingleTimeCommands(void)
{
    VkCommandBufferAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandPool = vk.command_pool,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(vk.device, &ai, &cmd);

    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(cmd, &bi);
    return cmd;
}

void VK_EndSingleTimeCommands(VkCommandBuffer cmd)
{
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
    };
    vkQueueSubmit(vk.graphics_queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(vk.graphics_queue);

    vkFreeCommandBuffers(vk.device, vk.command_pool, 1, &cmd);
}

VkShaderModule VK_CreateShaderModule(const uint32_t *code, size_t size)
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

void VK_BuildFrustumMatrix(float *out, float fov_x, float fov_y, float znear, float zfar)
{
    float xmax = znear * tanf(fov_x * (M_PIf / 360.0f));
    float ymax = znear * tanf(fov_y * (M_PIf / 360.0f));
    float depth = zfar - znear;

    memset(out, 0, sizeof(float) * 16);
    out[ 0] = znear / xmax;
    out[ 5] = -znear / ymax; /* Vulkan Y-down clip space */
    out[10] = -zfar / depth;
    out[11] = -1.0f;
    out[14] = -(zfar * znear) / depth;
}

void VK_BuildViewMatrix(float *out, const vec3_t org, const vec3_t angles)
{
    vec3_t axis[3];
    AnglesToAxis(angles, axis);

    out[ 0] = -axis[1][0]; out[ 4] = -axis[1][1]; out[ 8] = -axis[1][2]; out[12] =  DotProduct(axis[1], org);
    out[ 1] =  axis[2][0]; out[ 5] =  axis[2][1]; out[ 9] =  axis[2][2]; out[13] = -DotProduct(axis[2], org);
    out[ 2] = -axis[0][0]; out[ 6] = -axis[0][1]; out[10] = -axis[0][2]; out[14] =  DotProduct(axis[0], org);
    out[ 3] =  0.0f;       out[ 7] =  0.0f;       out[11] =  0.0f;       out[15] =  1.0f;
}

void VK_Mat4Mul(float *out, const float *a, const float *b)
{
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            out[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
}

static VkFormat pick_depth_format(void)
{
    static const VkFormat candidates[3] = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D24_UNORM_S8_UINT,
        VK_FORMAT_D16_UNORM,
    };
    for (int i = 0; i < 3; i++) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(vk.physical_device, candidates[i], &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            return candidates[i];
    }
    return VK_FORMAT_D32_SFLOAT;
}

static VkSampleCountFlagBits pick_msaa_samples(void)
{
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical_device, &props);
    VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts &
                                props.limits.framebufferDepthSampleCounts;

    int req = vk_msaa ? vk_msaa->integer : 4;
    if (req >= 8 && (counts & VK_SAMPLE_COUNT_8_BIT)) return VK_SAMPLE_COUNT_8_BIT;
    if (req >= 4 && (counts & VK_SAMPLE_COUNT_4_BIT)) return VK_SAMPLE_COUNT_4_BIT;
    if (req >= 2 && (counts & VK_SAMPLE_COUNT_2_BIT)) return VK_SAMPLE_COUNT_2_BIT;
    return VK_SAMPLE_COUNT_1_BIT;
}

static VkPresentModeKHR choose_present_mode(void)
{
    if (vk_vsync && vk_vsync->integer > 0)
        return VK_PRESENT_MODE_FIFO_KHR;

    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk.physical_device, vk.surface, &count, NULL);
    if (count == 0)
        return VK_PRESENT_MODE_FIFO_KHR;

    VkPresentModeKHR *modes = Z_Malloc(sizeof(*modes) * count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk.physical_device, vk.surface, &count, modes);

    VkPresentModeKHR chosen = VK_PRESENT_MODE_FIFO_KHR;
    for (uint32_t i = 0; i < count; i++) {
        if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
            chosen = VK_PRESENT_MODE_MAILBOX_KHR;
            break;
        }
        if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR)
            chosen = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }

    Z_Free(modes);
    return chosen;
}

static void destroy_post_pipelines(void)
{
    if (!vk.device)
        return;

    if (bloom_pipeline) { vkDestroyPipeline(vk.device, bloom_pipeline, NULL); bloom_pipeline = VK_NULL_HANDLE; }
    if (post_pipeline)  { vkDestroyPipeline(vk.device, post_pipeline, NULL);  post_pipeline = VK_NULL_HANDLE; }
    post_pipe_rp = VK_NULL_HANDLE;
}

static bool ensure_post_pipelines(void)
{
    if (post_pipeline && post_pipe_rp == vk.render_pass)
        return true;

    destroy_post_pipelines();

    VkShaderModule vert = VK_CreateShaderModule(post_vert_spv, sizeof(post_vert_spv));
    VkShaderModule bfrag = VK_CreateShaderModule(bloom_blur_frag_spv, sizeof(bloom_blur_frag_spv));
    VkShaderModule pfrag = VK_CreateShaderModule(post_frag_spv, sizeof(post_frag_spv));
    if (!vert || !bfrag || !pfrag) {
        if (vert) vkDestroyShaderModule(vk.device, vert, NULL);
        if (bfrag) vkDestroyShaderModule(vk.device, bfrag, NULL);
        if (pfrag) vkDestroyShaderModule(vk.device, pfrag, NULL);
        return false;
    }

    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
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
        .cullMode = VK_CULL_MODE_NONE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo msaa = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineDepthStencilStateCreateInfo ds = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_FALSE,
        .depthWriteEnable = VK_FALSE,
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

    VkPipelineShaderStageCreateInfo b_stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = bfrag, .pName = "main" },
    };
    VkGraphicsPipelineCreateInfo pci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = b_stages,
        .pVertexInputState = &vi,
        .pInputAssemblyState = &ia,
        .pViewportState = &vp,
        .pRasterizationState = &rast,
        .pMultisampleState = &msaa,
        .pDepthStencilState = &ds,
        .pColorBlendState = &blend,
        .pDynamicState = &dyn,
        .layout = bloom_pipe_layout,
        .renderPass = vk.bloom_render_pass,
    };
    bool ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &bloom_pipeline) == VK_SUCCESS);

    if (ok) {
        VkPipelineShaderStageCreateInfo p_stages[2] = {
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main" },
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = pfrag, .pName = "main" },
        };
        pci.pStages = p_stages;
        pci.layout = post_pipe_layout;
        pci.renderPass = vk.render_pass;
        ok = (vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pci, NULL, &post_pipeline) == VK_SUCCESS);
    }

    vkDestroyShaderModule(vk.device, vert, NULL);
    vkDestroyShaderModule(vk.device, bfrag, NULL);
    vkDestroyShaderModule(vk.device, pfrag, NULL);

    if (ok)
        post_pipe_rp = vk.render_pass;
    return ok;
}

static void destroy_swapchain(void)
{
    if (!vk.device)
        return;

    destroy_post_pipelines();

    if (vk.hdr_resolve_desc && vk.tex_desc_pool) {
        vkFreeDescriptorSets(vk.device, vk.tex_desc_pool, 1, &vk.hdr_resolve_desc);
        vk.hdr_resolve_desc = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 2; i++) {
        if (vk.bloom_desc[i] && vk.tex_desc_pool) {
            vkFreeDescriptorSets(vk.device, vk.tex_desc_pool, 1, &vk.bloom_desc[i]);
            vk.bloom_desc[i] = VK_NULL_HANDLE;
        }
        if (vk.bloom_fb[i])    { vkDestroyFramebuffer(vk.device, vk.bloom_fb[i], NULL); vk.bloom_fb[i] = VK_NULL_HANDLE; }
        if (vk.bloom_view[i])  { vkDestroyImageView(vk.device, vk.bloom_view[i], NULL); vk.bloom_view[i] = VK_NULL_HANDLE; }
        if (vk.bloom_image[i]) { vkDestroyImage(vk.device, vk.bloom_image[i], NULL); vk.bloom_image[i] = VK_NULL_HANDLE; }
        if (vk.bloom_mem[i])   { vkFreeMemory(vk.device, vk.bloom_mem[i], NULL); vk.bloom_mem[i] = VK_NULL_HANDLE; }
    }
    if (vk.bloom_render_pass) { vkDestroyRenderPass(vk.device, vk.bloom_render_pass, NULL); vk.bloom_render_pass = VK_NULL_HANDLE; }

    if (vk.hdr_framebuffer)   { vkDestroyFramebuffer(vk.device, vk.hdr_framebuffer, NULL); vk.hdr_framebuffer = VK_NULL_HANDLE; }
    if (vk.hdr_render_pass)   { vkDestroyRenderPass(vk.device, vk.hdr_render_pass, NULL); vk.hdr_render_pass = VK_NULL_HANDLE; }
    if (vk.hdr_depth_view)    { vkDestroyImageView(vk.device, vk.hdr_depth_view, NULL); vk.hdr_depth_view = VK_NULL_HANDLE; }
    if (vk.hdr_depth_image)   { vkDestroyImage(vk.device, vk.hdr_depth_image, NULL); vk.hdr_depth_image = VK_NULL_HANDLE; }
    if (vk.hdr_depth_mem)     { vkFreeMemory(vk.device, vk.hdr_depth_mem, NULL); vk.hdr_depth_mem = VK_NULL_HANDLE; }
    if (vk.hdr_resolve_view && vk.hdr_resolve_view != vk.hdr_color_view) {
        vkDestroyImageView(vk.device, vk.hdr_resolve_view, NULL);
    }
    vk.hdr_resolve_view = VK_NULL_HANDLE;
    if (vk.hdr_resolve_image) { vkDestroyImage(vk.device, vk.hdr_resolve_image, NULL); vk.hdr_resolve_image = VK_NULL_HANDLE; }
    if (vk.hdr_resolve_mem)   { vkFreeMemory(vk.device, vk.hdr_resolve_mem, NULL); vk.hdr_resolve_mem = VK_NULL_HANDLE; }
    if (vk.hdr_color_view)    { vkDestroyImageView(vk.device, vk.hdr_color_view, NULL); vk.hdr_color_view = VK_NULL_HANDLE; }
    if (vk.hdr_color_image)   { vkDestroyImage(vk.device, vk.hdr_color_image, NULL); vk.hdr_color_image = VK_NULL_HANDLE; }
    if (vk.hdr_color_mem)     { vkFreeMemory(vk.device, vk.hdr_color_mem, NULL); vk.hdr_color_mem = VK_NULL_HANDLE; }

    if (vk.framebuffers) {
        for (uint32_t i = 0; i < vk.image_count; i++) {
            if (vk.framebuffers[i])
                vkDestroyFramebuffer(vk.device, vk.framebuffers[i], NULL);
        }
        Z_Free(vk.framebuffers);
        vk.framebuffers = NULL;
    }

    if (vk.render_pass) {
        vkDestroyRenderPass(vk.device, vk.render_pass, NULL);
        vk.render_pass = VK_NULL_HANDLE;
    }

    if (vk.image_views) {
        for (uint32_t i = 0; i < vk.image_count; i++) {
            if (vk.image_views[i])
                vkDestroyImageView(vk.device, vk.image_views[i], NULL);
        }
        Z_Free(vk.image_views);
        vk.image_views = NULL;
    }

    if (vk.images) {
        Z_Free(vk.images);
        vk.images = NULL;
    }

    if (vk.swapchain) {
        vkDestroySwapchainKHR(vk.device, vk.swapchain, NULL);
        vk.swapchain = VK_NULL_HANDLE;
    }

    vk.image_count = 0;
}

static bool create_swapchain(void)
{
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical_device, vk.surface, &caps) != VK_SUCCESS)
        return false;

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        extent.width = Q_clip(r_config.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = Q_clip(r_config.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (extent.width == 0 || extent.height == 0)
        return false;

    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical_device, vk.surface, &format_count, NULL);
    if (!format_count)
        return false;

    VkSurfaceFormatKHR *formats = Z_Malloc(sizeof(*formats) * format_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical_device, vk.surface, &format_count, formats);

    VkSurfaceFormatKHR chosen_format = formats[0];
    for (uint32_t i = 0; i < format_count; i++) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM &&
            formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen_format = formats[i];
            break;
        }
    }
    Z_Free(formats);

    uint32_t img_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount)
        img_count = caps.maxImageCount;

    uint32_t queue_families[2] = { vk.graphics_family, vk.present_family };
    VkSwapchainCreateInfoKHR sci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = vk.surface,
        .minImageCount = img_count,
        .imageFormat = chosen_format.format,
        .imageColorSpace = chosen_format.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = choose_present_mode(),
        .clipped = VK_TRUE,
    };

    if (vk.graphics_family != vk.present_family) {
        sci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        sci.queueFamilyIndexCount = 2;
        sci.pQueueFamilyIndices = queue_families;
    } else {
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    if (vkCreateSwapchainKHR(vk.device, &sci, NULL, &vk.swapchain) != VK_SUCCESS)
        return false;

    vk.swapchain_format = chosen_format.format;
    vk.depth_format = pick_depth_format();
    vk.msaa_samples = pick_msaa_samples();
    vk.swapchain_extent = extent;

    vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &vk.image_count, NULL);
    vk.images = Z_Malloc(sizeof(VkImage) * vk.image_count);
    vk.image_views = Z_Mallocz(sizeof(VkImageView) * vk.image_count);
    vk.framebuffers = Z_Mallocz(sizeof(VkFramebuffer) * vk.image_count);
    vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &vk.image_count, vk.images);

    for (uint32_t i = 0; i < vk.image_count; i++) {
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = vk.images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk.swapchain_format,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        if (vkCreateImageView(vk.device, &ivci, NULL, &vk.image_views[i]) != VK_SUCCESS)
            return false;
    }

    /* Swapchain render pass (1x color only, for post-process + 2D HUD) */
    VkAttachmentDescription swap_att = {
        .format = vk.swapchain_format,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
    };
    VkAttachmentReference swap_ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription swap_sub = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &swap_ref,
    };
    VkSubpassDependency swap_dep = {
        .srcSubpass = VK_SUBPASS_EXTERNAL,
        .dstSubpass = 0,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
    };
    VkRenderPassCreateInfo rpci = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &swap_att,
        .subpassCount = 1,
        .pSubpasses = &swap_sub,
        .dependencyCount = 1,
        .pDependencies = &swap_dep,
    };
    if (vkCreateRenderPass(vk.device, &rpci, NULL, &vk.render_pass) != VK_SUCCESS)
        return false;

    for (uint32_t i = 0; i < vk.image_count; i++) {
        VkFramebufferCreateInfo fbci = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = vk.render_pass,
            .attachmentCount = 1,
            .pAttachments = &vk.image_views[i],
            .width = extent.width,
            .height = extent.height,
            .layers = 1,
        };
        if (vkCreateFramebuffer(vk.device, &fbci, NULL, &vk.framebuffers[i]) != VK_SUCCESS)
            return false;
    }

    /* Offscreen HDR + MSAA targets */
    bool msaa = (vk.msaa_samples > VK_SAMPLE_COUNT_1_BIT);
    VkFormat hdr_fmt = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImageUsageFlags hdr_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (msaa ? 0 : VK_IMAGE_USAGE_SAMPLED_BIT);

    if (!create_offscreen_image(extent.width, extent.height, hdr_fmt, vk.msaa_samples,
                                hdr_usage, VK_IMAGE_ASPECT_COLOR_BIT,
                                &vk.hdr_color_image, &vk.hdr_color_mem, &vk.hdr_color_view))
        return false;

    if (!create_offscreen_image(extent.width, extent.height, vk.depth_format, vk.msaa_samples,
                                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                                &vk.hdr_depth_image, &vk.hdr_depth_mem, &vk.hdr_depth_view))
        return false;

    if (msaa) {
        if (!create_offscreen_image(extent.width, extent.height, hdr_fmt, VK_SAMPLE_COUNT_1_BIT,
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                    VK_IMAGE_ASPECT_COLOR_BIT,
                                    &vk.hdr_resolve_image, &vk.hdr_resolve_mem, &vk.hdr_resolve_view))
            return false;
    } else {
        vk.hdr_resolve_view = vk.hdr_color_view;
    }

    VkAttachmentDescription hdr_atts[3] = {
        {
            .format = hdr_fmt,
            .samples = vk.msaa_samples,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = msaa ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = msaa ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        },
        {
            .format = vk.depth_format,
            .samples = vk.msaa_samples,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        },
        {
            .format = hdr_fmt,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        },
    };
    VkAttachmentReference hdr_color_ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference hdr_depth_ref = { .attachment = 1, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkAttachmentReference hdr_res_ref   = { .attachment = 2, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };

    VkSubpassDescription hdr_sub = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &hdr_color_ref,
        .pDepthStencilAttachment = &hdr_depth_ref,
        .pResolveAttachments = msaa ? &hdr_res_ref : NULL,
    };
    VkSubpassDependency hdr_deps[2] = {
        {
            .srcSubpass = VK_SUBPASS_EXTERNAL,
            .dstSubpass = 0,
            .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            .srcAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        },
        {
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        },
    };
    VkRenderPassCreateInfo hrpci = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = msaa ? 3 : 2,
        .pAttachments = hdr_atts,
        .subpassCount = 1,
        .pSubpasses = &hdr_sub,
        .dependencyCount = 2,
        .pDependencies = hdr_deps,
    };
    if (vkCreateRenderPass(vk.device, &hrpci, NULL, &vk.hdr_render_pass) != VK_SUCCESS)
        return false;

    VkImageView hdr_fb_atts[3] = { vk.hdr_color_view, vk.hdr_depth_view, vk.hdr_resolve_view };
    VkFramebufferCreateInfo hfbci = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = vk.hdr_render_pass,
        .attachmentCount = msaa ? 3 : 2,
        .pAttachments = hdr_fb_atts,
        .width = extent.width,
        .height = extent.height,
        .layers = 1,
    };
    if (vkCreateFramebuffer(vk.device, &hfbci, NULL, &vk.hdr_framebuffer) != VK_SUCCESS)
        return false;

    /* Half-res bloom targets */
    vk.bloom_extent.width = max(extent.width / 2, 1u);
    vk.bloom_extent.height = max(extent.height / 2, 1u);

    VkAttachmentDescription bloom_att = {
        .format = hdr_fmt,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkAttachmentReference bloom_ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription bloom_sub = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &bloom_ref,
    };
    VkRenderPassCreateInfo brpci = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &bloom_att,
        .subpassCount = 1,
        .pSubpasses = &bloom_sub,
        .dependencyCount = 2,
        .pDependencies = hdr_deps,
    };
    if (vkCreateRenderPass(vk.device, &brpci, NULL, &vk.bloom_render_pass) != VK_SUCCESS)
        return false;

    for (int i = 0; i < 2; i++) {
        if (!create_offscreen_image(vk.bloom_extent.width, vk.bloom_extent.height, hdr_fmt, VK_SAMPLE_COUNT_1_BIT,
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                    VK_IMAGE_ASPECT_COLOR_BIT,
                                    &vk.bloom_image[i], &vk.bloom_mem[i], &vk.bloom_view[i]))
            return false;

        VkFramebufferCreateInfo bfbci = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = vk.bloom_render_pass,
            .attachmentCount = 1,
            .pAttachments = &vk.bloom_view[i],
            .width = vk.bloom_extent.width,
            .height = vk.bloom_extent.height,
            .layers = 1,
        };
        if (vkCreateFramebuffer(vk.device, &bfbci, NULL, &vk.bloom_fb[i]) != VK_SUCCESS)
            return false;

        vk.bloom_desc[i] = alloc_image_desc(vk.bloom_view[i], vk.linear_clamp_sampler);
    }

    vk.hdr_resolve_desc = alloc_image_desc(vk.hdr_resolve_view, vk.linear_clamp_sampler);

    vk.swapchain_dirty = false;
    return true;
}

static bool recreate_swapchain(void)
{
    if (r_config.width <= 0 || r_config.height <= 0)
        return false;

    vkDeviceWaitIdle(vk.device);
    destroy_swapchain();
    return create_swapchain();
}

static bool init_post_layouts(void)
{
    VkSamplerCreateInfo sci = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    };
    if (vkCreateSampler(vk.device, &sci, NULL, &vk.linear_clamp_sampler) != VK_SUCCESS)
        return false;

    VkPushConstantRange b_pc = {
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(bloom_pc_t),
    };
    VkPipelineLayoutCreateInfo bpl = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &vk.tex_set_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &b_pc,
    };
    if (vkCreatePipelineLayout(vk.device, &bpl, NULL, &bloom_pipe_layout) != VK_SUCCESS)
        return false;

    VkDescriptorSetLayout post_sets[3] = { vk.tex_set_layout, vk.ubo_set_layout, vk.tex_set_layout };
    VkPushConstantRange p_pc = {
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(post_pc_t),
    };
    VkPipelineLayoutCreateInfo ppl = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 3,
        .pSetLayouts = post_sets,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &p_pc,
    };
    return vkCreatePipelineLayout(vk.device, &ppl, NULL, &post_pipe_layout) == VK_SUCCESS;
}

static void shutdown_post_layouts(void)
{
    if (!vk.device)
        return;

    destroy_post_pipelines();
    if (post_pipe_layout)  { vkDestroyPipelineLayout(vk.device, post_pipe_layout, NULL); post_pipe_layout = VK_NULL_HANDLE; }
    if (bloom_pipe_layout) { vkDestroyPipelineLayout(vk.device, bloom_pipe_layout, NULL); bloom_pipe_layout = VK_NULL_HANDLE; }
    if (vk.linear_clamp_sampler) { vkDestroySampler(vk.device, vk.linear_clamp_sampler, NULL); vk.linear_clamp_sampler = VK_NULL_HANDLE; }
}

static bool init_scene_ubo(void)
{
    VkDescriptorSetLayoutBinding binding = {
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    VkDescriptorSetLayoutCreateInfo dslci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &binding,
    };
    if (vkCreateDescriptorSetLayout(vk.device, &dslci, NULL, &vk.ubo_set_layout) != VK_SUCCESS)
        return false;

    VkDescriptorPoolSize pool_size = {
        .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = MAX_FRAMES_IN_FLIGHT,
    };
    VkDescriptorPoolCreateInfo dpci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = MAX_FRAMES_IN_FLIGHT,
        .poolSizeCount = 1,
        .pPoolSizes = &pool_size,
    };
    if (vkCreateDescriptorPool(vk.device, &dpci, NULL, &vk.ubo_desc_pool) != VK_SUCCESS)
        return false;

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (!VK_CreateBuffer(sizeof(vk_scene_ubo_t), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &vk.scene_ubo_buf[i], &vk.scene_ubo_mem[i]))
            return false;
        vkMapMemory(vk.device, vk.scene_ubo_mem[i], 0, sizeof(vk_scene_ubo_t), 0, &vk.scene_ubo_mapped[i]);

        VkDescriptorSetAllocateInfo dsai = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = vk.ubo_desc_pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &vk.ubo_set_layout,
        };
        if (vkAllocateDescriptorSets(vk.device, &dsai, &vk.scene_ubo_set[i]) != VK_SUCCESS)
            return false;

        VkDescriptorBufferInfo dbi = {
            .buffer = vk.scene_ubo_buf[i],
            .offset = 0,
            .range = sizeof(vk_scene_ubo_t),
        };
        VkWriteDescriptorSet wds = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = vk.scene_ubo_set[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &dbi,
        };
        vkUpdateDescriptorSets(vk.device, 1, &wds, 0, NULL);
    }

    return true;
}

static void shutdown_scene_ubo(void)
{
    if (!vk.device)
        return;

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (vk.scene_ubo_mapped[i]) vkUnmapMemory(vk.device, vk.scene_ubo_mem[i]);
        if (vk.scene_ubo_buf[i]) vkDestroyBuffer(vk.device, vk.scene_ubo_buf[i], NULL);
        if (vk.scene_ubo_mem[i]) vkFreeMemory(vk.device, vk.scene_ubo_mem[i], NULL);
    }
    if (vk.ubo_desc_pool) vkDestroyDescriptorPool(vk.device, vk.ubo_desc_pool, NULL);
    if (vk.ubo_set_layout) vkDestroyDescriptorSetLayout(vk.device, vk.ubo_set_layout, NULL);
}

static bool find_queue_families(VkPhysicalDevice dev, uint32_t *gfx, uint32_t *present)
{
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(dev, &count, NULL);
    if (!count)
        return false;

    VkQueueFamilyProperties *props = Z_Malloc(sizeof(*props) * count);
    vkGetPhysicalDeviceQueueFamilyProperties(dev, &count, props);

    bool has_gfx = false, has_present = false;
    for (uint32_t i = 0; i < count; i++) {
        if (props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            *gfx = i;
            has_gfx = true;
        }
        VkBool32 sup = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, vk.surface, &sup);
        if (sup) {
            *present = i;
            has_present = true;
        }
        if (has_gfx && has_present)
            break;
    }

    Z_Free(props);
    return has_gfx && has_present;
}

static bool pick_physical_device(void)
{
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(vk.instance, &count, NULL);
    if (!count)
        return false;

    VkPhysicalDevice *devs = Z_Malloc(sizeof(*devs) * count);
    vkEnumeratePhysicalDevices(vk.instance, &count, devs);

    VkPhysicalDevice best = VK_NULL_HANDLE;
    uint32_t best_gfx = 0, best_present = 0;

    for (uint32_t i = 0; i < count; i++) {
        uint32_t gfx = 0, present = 0;
        if (!find_queue_families(devs[i], &gfx, &present))
            continue;

        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(devs[i], &props);

        if (best == VK_NULL_HANDLE || props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            best = devs[i];
            best_gfx = gfx;
            best_present = present;
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
                break;
        }
    }

    Z_Free(devs);

    if (!best)
        return false;

    vk.physical_device = best;
    vk.graphics_family = best_gfx;
    vk.present_family = best_present;

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical_device, &props);

    VkPhysicalDeviceFeatures feats;
    vkGetPhysicalDeviceFeatures(vk.physical_device, &feats);
    vk.has_anisotropy = (feats.samplerAnisotropy == VK_TRUE);
    vk.max_anisotropy = vk.has_anisotropy ? props.limits.maxSamplerAnisotropy : 1.0f;

    Com_Printf("Vulkan device: %s (API %u.%u.%u, AF %.0fx)\n",
               props.deviceName,
               VK_VERSION_MAJOR(props.apiVersion),
               VK_VERSION_MINOR(props.apiVersion),
               VK_VERSION_PATCH(props.apiVersion),
               min(vk.max_anisotropy, 16.0f));

    return true;
}

static void VK_R_Shutdown(bool total);

static bool VK_R_Init(bool total)
{
    if (!total)
        return true;

    Com_Printf("------- VK_R_Init -------\n");

    vk_validation = Cvar_Get("vk_validation", "0", CVAR_ARCHIVE | CVAR_LATCH);
    vk_vsync = Cvar_Get("vk_vsync", "0", CVAR_ARCHIVE);
    vk_vsync->changed = swapchain_cvar_changed;
    vk_msaa = Cvar_Get("vk_msaa", "4", CVAR_ARCHIVE);
    vk_msaa->changed = swapchain_cvar_changed;
    vk_bloom = Cvar_Get("vk_bloom", "1", CVAR_ARCHIVE);
    vk_bloom_intensity = Cvar_Get("vk_bloom_intensity", "0.35", CVAR_ARCHIVE);
    vk_bloom_threshold = Cvar_Get("vk_bloom_threshold", "0.85", CVAR_ARCHIVE);
    vk_fxaa = Cvar_Get("vk_fxaa", "1", CVAR_ARCHIVE);

    /* Register cvars expected by Kingpin anti-cheat servers */
    Cvar_Get("gl_partscale", "2", 0);
    Cvar_Get("gl_partstyle", "0", 0);
    Cvar_Get("gl_beamstyle", "0", 0);
    Cvar_Get("gl_celshading", "0", 0);
    Cvar_Get("gl_dotshading", "1", 0);
    Cvar_Get("gl_shadows", "0", CVAR_ARCHIVE);
    Cvar_Get("gl_modulate", "1", CVAR_ARCHIVE);
    Cvar_Get("gl_modulate_world", "1", 0);
    Cvar_Get("gl_coloredlightmaps", "1", 0);
    Cvar_Get("gl_lightmap_bits", "0", 0);
    Cvar_Get("gl_brightness", "0", 0);
    Cvar_Get("gl_dynamic", "1", 0);
    Cvar_Get("gl_specular", "1", CVAR_ARCHIVE);
    Cvar_Get("gl_dlight_falloff", "1", 0);
    Cvar_Get("gl_modulate_entities", "1", 0);
    Cvar_Get("gl_doublelight_entities", "1", 0);
    Cvar_Get("gl_glowmap_intensity", "0.75", 0);
    Cvar_Get("gl_flarespeed", "8", 0);
    Cvar_Get("gl_fontshadow", "0", 0);
    Cvar_Get("gl_shaders", "1", 0);
    Cvar_Get("gl_damageblend_frac", "0.2", 0);
    Cvar_Get("gl_waterwarp", "0", 0);
    Cvar_Get("gl_fog", "1", 0);
    Cvar_Get("gl_bloom", "0", 0);
    Cvar_Get("gl_swapinterval", "1", CVAR_ARCHIVE);
    Cvar_Get("gl_znear", "2", CVAR_CHEAT);
    Cvar_Get("gl_drawworld", "1", CVAR_CHEAT);
    Cvar_Get("gl_drawentities", "1", CVAR_CHEAT);
    Cvar_Get("gl_drawsky", "1", 0);
    Cvar_Get("gl_draworder", "1", 0);
    Cvar_Get("gl_showtris", "0", CVAR_CHEAT);
    Cvar_Get("gl_showorigins", "0", CVAR_CHEAT);
    Cvar_Get("gl_showtearing", "0", CVAR_CHEAT);
    Cvar_Get("gl_showbloom", "0", CVAR_CHEAT);
    Cvar_Get("gl_showstats", "0", 0);
    Cvar_Get("gl_showscrap", "0", CVAR_CHEAT);
    Cvar_Get("gl_nobind", "0", CVAR_CHEAT);
    Cvar_Get("gl_novbo", "0", 0);
    Cvar_Get("gl_test", "0", 0);
    Cvar_Get("gl_cull_nodes", "1", 0);
    Cvar_Get("gl_cull_models", "1", 0);
    Cvar_Get("gl_clear", "0", 0);
    Cvar_Get("gl_clearcolor", "black", 0);
    Cvar_Get("gl_finish", "0", 0);
    Cvar_Get("gl_novis", "0", 0);
    Cvar_Get("gl_lockpvs", "0", CVAR_CHEAT);
    Cvar_Get("gl_lightmap", "0", CVAR_CHEAT);
    Cvar_Get("r_fullbright", "0", CVAR_CHEAT);
    Cvar_Get("r_drawworld", "1", 0);
    Cvar_Get("r_hires", "1", CVAR_ARCHIVE);
    Cvar_Get("gl_vertexlight", "0", 0);
    Cvar_Get("gl_lightgrid", "1", 0);
    Cvar_Get("gl_polyblend", "1", 0);
    Cvar_Get("gl_showerrors", "1", 0);
    Cvar_Get("gl_texturemode", "GL_LINEAR_MIPMAP_LINEAR", CVAR_ARCHIVE);
    Cvar_Get("gl_texturebits", "0", 0);
    Cvar_Get("gl_anisotropy", "1", 0);
    Cvar_Get("gl_noscrap", "0", 0);
    Cvar_Get("gl_round_down", "0", 0);
    Cvar_Get("gl_picmip", "0", 0);
    Cvar_Get("gl_maxtexsize", "256", CVAR_ARCHIVE);
    Cvar_Get("gl_downsample_skins", "1", 0);
    Cvar_Get("gl_gamma_scale_pics", "0", 0);
    Cvar_Get("gl_upscale_pcx", "0", 0);
    Cvar_Get("gl_saturation", "1", 0);
    Cvar_Get("gl_invert", "0", 0);
    Cvar_Get("gl_partshape", "0", 0);
    Cvar_Get("gl_cubemaps", "0", 0);
    Cvar_Get("intensity", "2", 0);
    vk_gamma = Cvar_Get("vid_gamma", "1", CVAR_ARCHIVE);

    if (!vid->vk_get_instance_extensions || !vid->vk_create_surface) {
        Com_SetLastError("Video driver does not support Vulkan");
        return false;
    }

    if (!vid->init())
        return false;

    unsigned ext_count = 0;
    if (!vid->vk_get_instance_extensions(&ext_count, NULL) || ext_count == 0) {
        Com_SetLastError("Failed to query Vulkan instance extensions");
        vid->shutdown();
        return false;
    }

    const char **exts = Z_Malloc(sizeof(char *) * ext_count);
    if (!vid->vk_get_instance_extensions(&ext_count, exts)) {
        Z_Free(exts);
        Com_SetLastError("Failed to get Vulkan instance extensions");
        vid->shutdown();
        return false;
    }

    const char *layers[] = { "VK_LAYER_KHRONOS_validation" };
    VkApplicationInfo app_info = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = PRODUCT,
        .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
        .pEngineName = "OpenKP",
        .engineVersion = VK_MAKE_VERSION(1, 0, 0),
        .apiVersion = VK_API_VERSION_1_1,
    };

    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app_info,
        .enabledExtensionCount = ext_count,
        .ppEnabledExtensionNames = exts,
        .enabledLayerCount = vk_validation->integer ? 1 : 0,
        .ppEnabledLayerNames = vk_validation->integer ? layers : NULL,
    };

    VkResult res = vkCreateInstance(&ici, NULL, &vk.instance);
    Z_Free(exts);

    if (res != VK_SUCCESS) {
        Com_SetLastError("vkCreateInstance failed");
        vid->shutdown();
        return false;
    }

    if (!vid->vk_create_surface(vk.instance, &vk.surface)) {
        Com_SetLastError("Failed to create Vulkan surface");
        vkDestroyInstance(vk.instance, NULL);
        vk.instance = VK_NULL_HANDLE;
        vid->shutdown();
        return false;
    }

    if (!pick_physical_device()) {
        Com_SetLastError("No suitable Vulkan GPU found");
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vkDestroyInstance(vk.instance, NULL);
        memset(&vk, 0, sizeof(vk));
        vid->shutdown();
        return false;
    }

    float priority = 1.0f;
    VkDeviceQueueCreateInfo qcis[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = vk.graphics_family,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        },
        {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = vk.present_family,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        },
    };
    VkPhysicalDeviceFeatures enabled_features = {
        .samplerAnisotropy = vk.has_anisotropy ? VK_TRUE : VK_FALSE,
    };
    const char *dev_exts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = (vk.graphics_family != vk.present_family) ? 2 : 1,
        .pQueueCreateInfos = qcis,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = dev_exts,
        .pEnabledFeatures = &enabled_features,
    };

    if (vkCreateDevice(vk.physical_device, &dci, NULL, &vk.device) != VK_SUCCESS) {
        Com_SetLastError("vkCreateDevice failed");
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vkDestroyInstance(vk.instance, NULL);
        memset(&vk, 0, sizeof(vk));
        vid->shutdown();
        return false;
    }

    vkGetDeviceQueue(vk.device, vk.graphics_family, 0, &vk.graphics_queue);
    vkGetDeviceQueue(vk.device, vk.present_family, 0, &vk.present_queue);

    VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = vk.graphics_family,
    };
    if (vkCreateCommandPool(vk.device, &cpci, NULL, &vk.command_pool) != VK_SUCCESS) {
        Com_SetLastError("vkCreateCommandPool failed");
        vk.initialized = true;
        VK_R_Shutdown(true);
        return false;
    }

    VkCommandBufferAllocateInfo cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = vk.command_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = MAX_FRAMES_IN_FLIGHT,
    };
    vkAllocateCommandBuffers(vk.device, &cbai, vk.command_buffers);

    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fci = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        vkCreateSemaphore(vk.device, &sci, NULL, &vk.image_available[i]);
        vkCreateSemaphore(vk.device, &sci, NULL, &vk.render_finished[i]);
        vkCreateFence(vk.device, &fci, NULL, &vk.in_flight[i]);
    }

    vk.initialized = true;

    if (!VK_InitTextures() || !init_scene_ubo() || !init_post_layouts() ||
        !VK_Init2D() || !VK_InitWorld() || !VK_InitModels()) {
        Com_SetLastError("Failed to initialize Vulkan subsystems");
        VK_R_Shutdown(true);
        return false;
    }

    IMG_Init();
    IMG_GetPalette();

    vk.swapchain_dirty = true;
    Com_Printf("-----------------------\n");
    return true;
}

static void VK_R_Shutdown(bool total)
{
    if (!total || !vk.initialized)
        return;

    if (vk_vsync) vk_vsync->changed = NULL;
    if (vk_msaa)  vk_msaa->changed = NULL;

    VK_ShutdownModels();
    VK_ShutdownWorld();
    IMG_FreeAll();
    IMG_Shutdown();

    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        VK_Shutdown2D();
        shutdown_post_layouts();
        shutdown_scene_ubo();
        VK_ShutdownTextures();
        destroy_swapchain();

        for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            if (vk.in_flight[i])
                vkDestroyFence(vk.device, vk.in_flight[i], NULL);
            if (vk.render_finished[i])
                vkDestroySemaphore(vk.device, vk.render_finished[i], NULL);
            if (vk.image_available[i])
                vkDestroySemaphore(vk.device, vk.image_available[i], NULL);
        }

        if (vk.command_pool)
            vkDestroyCommandPool(vk.device, vk.command_pool, NULL);

        vkDestroyDevice(vk.device, NULL);
    }

    if (vk.surface)
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    if (vk.instance)
        vkDestroyInstance(vk.instance, NULL);

    memset(&vk, 0, sizeof(vk));

    if (vid && vid->shutdown)
        vid->shutdown();
}

static void VK_R_ModeChanged(int width, int height, int flags)
{
    r_config.width = width;
    r_config.height = height;
    r_config.flags = flags;
    vk.swapchain_dirty = true;
}

void VK_EnsureSwapchainPass(void)
{
    if (!vk.frame_active || vk.in_swapchain_pass)
        return;

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];
    VkClearValue clear = { .color = { { 0.0f, 0.0f, 0.0f, 1.0f } } };
    VkRenderPassBeginInfo rpbi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = vk.render_pass,
        .framebuffer = vk.framebuffers[vk.image_index],
        .renderArea = { .extent = vk.swapchain_extent },
        .clearValueCount = 1,
        .pClearValues = &clear,
    };
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    vk.in_swapchain_pass = true;
}

static void VK_R_BeginFrame(void)
{
    vk.frame_active = false;
    vk.in_swapchain_pass = false;

    if (!vk.initialized || r_config.width <= 0 || r_config.height <= 0)
        return;

    if (vk.swapchain_dirty && !recreate_swapchain())
        return;

    uint32_t fi = vk.frame_index;
    vkWaitForFences(vk.device, 1, &vk.in_flight[fi], VK_TRUE, UINT64_MAX);

    VkResult res = vkAcquireNextImageKHR(vk.device, vk.swapchain, UINT64_MAX,
                                         vk.image_available[fi], VK_NULL_HANDLE,
                                         &vk.image_index);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) {
        vk.swapchain_dirty = true;
        return;
    }
    if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
        return;

    vkResetFences(vk.device, 1, &vk.in_flight[fi]);

    VkCommandBuffer cmd = vk.command_buffers[fi];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo cbbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(cmd, &cbbi);

    vk.frame_active = true;
    VK_BeginFrame2D();
}

static void VK_R_EndFrame(void)
{
    if (!vk.frame_active)
        return;

    VK_EnsureSwapchainPass();
    VK_Flush2D();

    uint32_t fi = vk.frame_index;
    VkCommandBuffer cmd = vk.command_buffers[fi];

    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &vk.image_available[fi],
        .pWaitDstStageMask = &wait_stage,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &vk.render_finished[fi],
    };
    vkQueueSubmit(vk.graphics_queue, 1, &si, vk.in_flight[fi]);

    VkPresentInfoKHR pi = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &vk.render_finished[fi],
        .swapchainCount = 1,
        .pSwapchains = &vk.swapchain,
        .pImageIndices = &vk.image_index,
    };
    VkResult res = vkQueuePresentKHR(vk.present_queue, &pi);
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR)
        vk.swapchain_dirty = true;

    vk.frame_index = (fi + 1) % MAX_FRAMES_IN_FLIGHT;
    vk.frame_active = false;
    vk.in_swapchain_pass = false;
}

static void VK_R_BeginRegistration(const char *map)
{
    r_registration_sequence++;
    VK_LoadWorld(map);
}

static void VK_R_EndRegistration(void)
{
    IMG_FreeUnused();
    VK_FreeUnusedModels();
}

static void run_bloom_and_post(const refdef_t *fd, VkCommandBuffer cmd)
{
    if (!ensure_post_pipelines())
        return;

    bool do_bloom = (vk_bloom && vk_bloom->integer != 0 && vk_bloom_intensity->value > 0.0f);

    if (do_bloom) {
        VkViewport bvp = { 0.0f, 0.0f, (float)vk.bloom_extent.width, (float)vk.bloom_extent.height, 0.0f, 1.0f };
        VkRect2D bsc = { .extent = vk.bloom_extent };

        /* Pass A: hdr_resolve -> bloom[0] (bright-extract + horizontal blur) */
        VkRenderPassBeginInfo brp = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = vk.bloom_render_pass,
            .framebuffer = vk.bloom_fb[0],
            .renderArea = { .extent = vk.bloom_extent },
        };
        vkCmdBeginRenderPass(cmd, &brp, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_pipeline);
        vkCmdSetViewport(cmd, 0, 1, &bvp);
        vkCmdSetScissor(cmd, 0, 1, &bsc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                bloom_pipe_layout, 0, 1, &vk.hdr_resolve_desc, 0, NULL);
        bloom_pc_t bpc = {
            .texel_size = { 1.0f / (float)vk.bloom_extent.width, 1.0f / (float)vk.bloom_extent.height },
            .horizontal = 1,
            .threshold = vk_bloom_threshold->value,
        };
        vkCmdPushConstants(cmd, bloom_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(bpc), &bpc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);

        /* Pass B: bloom[0] -> bloom[1] (vertical blur) */
        brp.framebuffer = vk.bloom_fb[1];
        vkCmdBeginRenderPass(cmd, &brp, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                bloom_pipe_layout, 0, 1, &vk.bloom_desc[0], 0, NULL);
        bpc.horizontal = 0;
        bpc.threshold = 0.0f;
        vkCmdPushConstants(cmd, bloom_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(bpc), &bpc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    }

    VK_EnsureSwapchainPass();

    VkViewport svp = { 0.0f, 0.0f, (float)vk.swapchain_extent.width, (float)vk.swapchain_extent.height, 0.0f, 1.0f };
    VkRect2D ssc = { .extent = vk.swapchain_extent };
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, post_pipeline);
    vkCmdSetViewport(cmd, 0, 1, &svp);
    vkCmdSetScissor(cmd, 0, 1, &ssc);

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            post_pipe_layout, 0, 1, &vk.hdr_resolve_desc, 0, NULL);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            post_pipe_layout, 1, 1, &vk.scene_ubo_set[vk.frame_index], 0, NULL);
    VkDescriptorSet bloom_src = do_bloom ? vk.bloom_desc[1] : VK_GetTextureDescriptor(VK_TEXNUM_WHITE);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            post_pipe_layout, 2, 1, &bloom_src, 0, NULL);

    post_pc_t ppc = {
        .texel_size = { 1.0f / (float)vk.swapchain_extent.width, 1.0f / (float)vk.swapchain_extent.height },
        .time = fd->time,
        .gamma = vk_gamma ? Cvar_ClampValue(vk_gamma, 0.3f, 3.0f) : 1.0f,
        .bloom_intensity = do_bloom ? vk_bloom_intensity->value : 0.0f,
        .flags = ((fd->rdflags & RDF_UNDERWATER) ? 1u : 0u) |
                 ((vk_fxaa && vk_fxaa->integer) ? 2u : 0u),
    };
    vkCmdPushConstants(cmd, post_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ppc), &ppc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

static void VK_R_RenderFrame(const refdef_t *fd)
{
    if (!vk.frame_active || !fd || fd->width <= 0 || fd->height <= 0)
        return;

    if (vk.in_swapchain_pass) {
        VK_Flush2D();
        return;
    }

    float znear = 4.0f;
    float zfar = (fd->rdflags & RDF_NOWORLDMODEL) ? 2048.0f : (VK_WorldSize() * 2.0f);

    float proj[16], view[16];
    VK_BuildFrustumMatrix(proj, fd->fov_x, fd->fov_y, znear, zfar);
    VK_BuildViewMatrix(view, fd->vieworg, fd->viewangles);

    vk_scene_ubo_t ubo;
    memset(&ubo, 0, sizeof(ubo));
    VK_Mat4Mul(ubo.view_proj, proj, view);

    vec3_t fwd, right, up;
    AngleVectors(fd->viewangles, fwd, right, up);
    VectorCopy(fd->vieworg, ubo.view_org);
    ubo.view_org[3] = fd->time;
    VectorCopy(right, ubo.view_right);
    ubo.view_right[3] = fd->fog.density;
    VectorCopy(up, ubo.view_up);
    ubo.fog_color[0] = fd->fog.color[0];
    ubo.fog_color[1] = fd->fog.color[1];
    ubo.fog_color[2] = fd->fog.color[2];
    ubo.fog_color[3] = (fd->fog.density > 0.0f) ? 1.0f : 0.0f;

    uint32_t ndl = min((uint32_t)fd->num_dlights, (uint32_t)MAX_VK_DLIGHTS);
    ubo.num_dlights = ndl;
    for (uint32_t i = 0; i < ndl; i++) {
        const dlight_t *dl = &fd->dlights[i];
        VectorCopy(dl->origin, ubo.dlights[i].origin);
        ubo.dlights[i].origin[3] = dl->intensity;
        VectorCopy(dl->color, ubo.dlights[i].color);
    }

    memcpy(vk.scene_ubo_mapped[vk.frame_index], &ubo, sizeof(ubo));

    VkCommandBuffer cmd = vk.command_buffers[vk.frame_index];
    VkClearValue hdr_clears[2] = {
        { .color = { { 0.0f, 0.0f, 0.0f, 1.0f } } },
        { .depthStencil = { 1.0f, 0 } },
    };
    VkRenderPassBeginInfo hrpbi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = vk.hdr_render_pass,
        .framebuffer = vk.hdr_framebuffer,
        .renderArea = { .extent = vk.swapchain_extent },
        .clearValueCount = 2,
        .pClearValues = hdr_clears,
    };
    vkCmdBeginRenderPass(cmd, &hrpbi, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp = {
        .x = (float)fd->x,
        .y = (float)fd->y,
        .width = (float)fd->width,
        .height = (float)fd->height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor = {
        .offset = { max(fd->x, 0), max(fd->y, 0) },
        .extent = { (uint32_t)fd->width, (uint32_t)fd->height },
    };

    if (!(fd->rdflags & RDF_NOWORLDMODEL))
        VK_DrawWorld(fd, &vp, &scissor);

    VK_DrawEntitiesAndFX(fd, &vp, &scissor);

    vkCmdEndRenderPass(cmd);

    run_bloom_and_post(fd, cmd);

    /* Draw underwater/damage fullscreen blends */
    if (fd->screen_blend[3] > 0.0f || fd->damage_blend[3] > 0.0f) {
        VK_R_SetScale(1.0f);
        if (fd->screen_blend[3] > 0.0f) {
            color_t col;
            col.u8[0] = (uint8_t)(Q_clipf(fd->screen_blend[0], 0.0f, 1.0f) * 255.0f);
            col.u8[1] = (uint8_t)(Q_clipf(fd->screen_blend[1], 0.0f, 1.0f) * 255.0f);
            col.u8[2] = (uint8_t)(Q_clipf(fd->screen_blend[2], 0.0f, 1.0f) * 255.0f);
            col.u8[3] = (uint8_t)(Q_clipf(fd->screen_blend[3], 0.0f, 1.0f) * 255.0f);
            VK_R_DrawFill32(fd->x, fd->y, fd->width, fd->height, col.u32);
        }
        if (fd->damage_blend[3] > 0.0f) {
            color_t col;
            col.u8[0] = (uint8_t)(Q_clipf(fd->damage_blend[0], 0.0f, 1.0f) * 255.0f);
            col.u8[1] = (uint8_t)(Q_clipf(fd->damage_blend[1], 0.0f, 1.0f) * 255.0f);
            col.u8[2] = (uint8_t)(Q_clipf(fd->damage_blend[2], 0.0f, 1.0f) * 255.0f);
            col.u8[3] = (uint8_t)(Q_clipf(fd->damage_blend[3], 0.0f, 1.0f) * 255.0f);
            VK_R_DrawFill32(fd->x, fd->y, fd->width, fd->height, col.u32);
        }
        VK_Flush2D();
    }
}

static bool VK_R_VideoSync(void) { return true; }
static r_opengl_config_t VK_R_GetGLConfig(void) { return (r_opengl_config_t){ 0 }; }
static unsigned VK_R_GetDriverMask(void) { return 0; }

const ref_export_t ref_vk = {
    .Init = VK_R_Init,
    .Shutdown = VK_R_Shutdown,
    .BeginRegistration = VK_R_BeginRegistration,
    .RegisterModel = VK_R_RegisterModel,
    .RegisterImage = GL_R_RegisterImage,
    .SetSky = VK_R_SetSky,
    .EndRegistration = VK_R_EndRegistration,
    .RenderFrame = VK_R_RenderFrame,
    .LightPoint = VK_R_LightPoint,
    .ClearColor = VK_R_ClearColor,
    .SetAlpha = VK_R_SetAlpha,
    .SetColor = VK_R_SetColor,
    .SetClipRect = VK_R_SetClipRect,
    .ClampScale = VK_R_ClampScale,
    .SetScale = VK_R_SetScale,
    .DrawChar = VK_R_DrawChar,
    .DrawString = VK_R_DrawString,
    .DrawSizedString = VK_R_DrawSizedString,
    .GetPicSize = GL_R_GetPicSize,
    .DrawPic = VK_R_DrawPic,
    .DrawStretchPic = VK_R_DrawStretchPic,
    .DrawKeepAspectPic = VK_R_DrawKeepAspectPic,
    .DrawStretchRaw = VK_R_DrawStretchRaw,
    .UpdateRawPic = VK_R_UpdateRawPic,
    .TileClear = VK_R_TileClear,
    .DrawFill8 = VK_R_DrawFill8,
    .DrawFill32 = VK_R_DrawFill32,
    .BeginFrame = VK_R_BeginFrame,
    .EndFrame = VK_R_EndFrame,
    .ModeChanged = VK_R_ModeChanged,
    .VideoSync = VK_R_VideoSync,
    .GetGLConfig = VK_R_GetGLConfig,
    .GetDriverMask = VK_R_GetDriverMask,
};
