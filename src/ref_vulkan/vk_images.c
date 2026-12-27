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

typedef struct {
    bool used;
    uint32_t width;
    uint32_t height;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkSampler sampler;
    VkDescriptorSet desc_set;
} vk_tex_t;

static vk_tex_t vk_textures[VK_TOTAL_TEX_SLOTS];

static void free_tex_slot(unsigned slot)
{
    if (slot == 0 || slot >= VK_TOTAL_TEX_SLOTS)
        return;

    vk_tex_t *t = &vk_textures[slot];
    if (!t->used)
        return;

    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        if (t->desc_set && vk.tex_desc_pool)
            vkFreeDescriptorSets(vk.device, vk.tex_desc_pool, 1, &t->desc_set);
        if (t->sampler)
            vkDestroySampler(vk.device, t->sampler, NULL);
        if (t->view)
            vkDestroyImageView(vk.device, t->view, NULL);
        if (t->image)
            vkDestroyImage(vk.device, t->image, NULL);
        if (t->memory)
            vkFreeMemory(vk.device, t->memory, NULL);
    }

    memset(t, 0, sizeof(*t));
}

bool VK_UploadTextureSlot(unsigned slot, uint32_t width, uint32_t height,
                          const void *rgba, bool nearest, bool repeat, bool mipmap)
{
    if (slot == 0 || slot >= VK_TOTAL_TEX_SLOTS || width == 0 || height == 0 || !rgba)
        return false;

    free_tex_slot(slot);

    vk_tex_t *t = &vk_textures[slot];
    VkDeviceSize size = (VkDeviceSize)width * height * 4;

    uint32_t mip_levels = 1;
    if (mipmap && !nearest && (width > 1 || height > 1)) {
        uint32_t m = max(width, height);
        while (m > 1) {
            m >>= 1;
            mip_levels++;
        }
    }

    VkBuffer staging_buf = VK_NULL_HANDLE;
    VkDeviceMemory staging_mem = VK_NULL_HANDLE;
    if (!VK_CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &staging_buf, &staging_mem))
        return false;

    void *mapped = NULL;
    vkMapMemory(vk.device, staging_mem, 0, size, 0, &mapped);
    memcpy(mapped, rgba, size);
    vkUnmapMemory(vk.device, staging_mem);

    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (mip_levels > 1)
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { width, height, 1 },
        .mipLevels = mip_levels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk.device, &ici, NULL, &t->image) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, staging_buf, NULL);
        vkFreeMemory(vk.device, staging_mem, NULL);
        return false;
    }

    VkMemoryRequirements mem_req;
    vkGetImageMemoryRequirements(vk.device, t->image, &mem_req);
    uint32_t mem_type = VK_FindMemoryType(mem_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_type == UINT32_MAX) {
        vkDestroyImage(vk.device, t->image, NULL);
        vkDestroyBuffer(vk.device, staging_buf, NULL);
        vkFreeMemory(vk.device, staging_mem, NULL);
        t->image = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_req.size,
        .memoryTypeIndex = mem_type,
    };
    if (vkAllocateMemory(vk.device, &mai, NULL, &t->memory) != VK_SUCCESS) {
        vkDestroyImage(vk.device, t->image, NULL);
        vkDestroyBuffer(vk.device, staging_buf, NULL);
        vkFreeMemory(vk.device, staging_mem, NULL);
        t->image = VK_NULL_HANDLE;
        return false;
    }
    vkBindImageMemory(vk.device, t->image, t->memory, 0);

    VkCommandBuffer cmd = VK_BeginSingleTimeCommands();

    VkImageMemoryBarrier to_dst = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = t->image,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_levels, 0, 1 },
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                         0, NULL, 0, NULL, 1, &to_dst);

    VkBufferImageCopy region = {
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { width, height, 1 },
    };
    vkCmdCopyBufferToImage(cmd, staging_buf, t->image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    int32_t mip_w = (int32_t)width;
    int32_t mip_h = (int32_t)height;
    for (uint32_t i = 1; i < mip_levels; i++) {
        VkImageMemoryBarrier prev_to_src = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = t->image,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 1, 0, 1 },
        };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             0, NULL, 0, NULL, 1, &prev_to_src);

        int32_t next_w = mip_w > 1 ? mip_w / 2 : 1;
        int32_t next_h = mip_h > 1 ? mip_h / 2 : 1;
        VkImageBlit blit = {
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1 },
            .srcOffsets = { { 0, 0, 0 }, { mip_w, mip_h, 1 } },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 },
            .dstOffsets = { { 0, 0, 0 }, { next_w, next_h, 1 } },
        };
        vkCmdBlitImage(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);

        VkImageMemoryBarrier prev_to_shader = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = t->image,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 1, 0, 1 },
        };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                             0, NULL, 0, NULL, 1, &prev_to_shader);

        mip_w = next_w;
        mip_h = next_h;
    }

    VkImageMemoryBarrier last_to_shader = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = t->image,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mip_levels - 1, 1, 0, 1 },
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                         0, NULL, 0, NULL, 1, &last_to_shader);

    VK_EndSingleTimeCommands(cmd);

    vkDestroyBuffer(vk.device, staging_buf, NULL);
    vkFreeMemory(vk.device, staging_mem, NULL);

    VkImageViewCreateInfo ivci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_levels, 0, 1 },
    };
    if (vkCreateImageView(vk.device, &ivci, NULL, &t->view) != VK_SUCCESS) {
        t->used = true;
        free_tex_slot(slot);
        return false;
    }

    VkFilter filter = nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    VkSamplerAddressMode addr = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                       : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSamplerCreateInfo sci = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = filter,
        .minFilter = filter,
        .mipmapMode = (mip_levels > 1) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = addr,
        .addressModeV = addr,
        .addressModeW = addr,
        .anisotropyEnable = (mip_levels > 1 && vk.has_anisotropy) ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = (mip_levels > 1 && vk.has_anisotropy) ? min(vk.max_anisotropy, 16.0f) : 1.0f,
        .maxLod = (float)mip_levels,
    };
    if (vkCreateSampler(vk.device, &sci, NULL, &t->sampler) != VK_SUCCESS) {
        t->used = true;
        free_tex_slot(slot);
        return false;
    }

    VkDescriptorSetAllocateInfo dsai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk.tex_desc_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &vk.tex_set_layout,
    };
    if (vkAllocateDescriptorSets(vk.device, &dsai, &t->desc_set) != VK_SUCCESS) {
        t->used = true;
        free_tex_slot(slot);
        return false;
    }

    VkDescriptorImageInfo dii = {
        .sampler = t->sampler,
        .imageView = t->view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet wds = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = t->desc_set,
        .dstBinding = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &dii,
    };
    vkUpdateDescriptorSets(vk.device, 1, &wds, 0, NULL);

    t->width = width;
    t->height = height;
    t->used = true;
    return true;
}

bool VK_InitTextures(void)
{
    memset(vk_textures, 0, sizeof(vk_textures));

    VkDescriptorSetLayoutBinding binding = {
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    VkDescriptorSetLayoutCreateInfo dslci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &binding,
    };
    if (vkCreateDescriptorSetLayout(vk.device, &dslci, NULL, &vk.tex_set_layout) != VK_SUCCESS)
        return false;

    VkDescriptorPoolSize pool_size = {
        .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = VK_TOTAL_TEX_SLOTS,
    };
    VkDescriptorPoolCreateInfo dpci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
        .maxSets = VK_TOTAL_TEX_SLOTS,
        .poolSizeCount = 1,
        .pPoolSizes = &pool_size,
    };
    if (vkCreateDescriptorPool(vk.device, &dpci, NULL, &vk.tex_desc_pool) != VK_SUCCESS)
        return false;

    static const uint32_t white_px = 0xFFFFFFFFu;
    if (!VK_UploadTextureSlot(VK_TEXNUM_WHITE, 1, 1, &white_px, true, true, false))
        return false;

    return true;
}

void VK_ShutdownTextures(void)
{
    for (unsigned i = 1; i < VK_TOTAL_TEX_SLOTS; i++)
        free_tex_slot(i);

    if (vk.tex_desc_pool) {
        vkDestroyDescriptorPool(vk.device, vk.tex_desc_pool, NULL);
        vk.tex_desc_pool = VK_NULL_HANDLE;
    }
    if (vk.tex_set_layout) {
        vkDestroyDescriptorSetLayout(vk.device, vk.tex_set_layout, NULL);
        vk.tex_set_layout = VK_NULL_HANDLE;
    }
}

void VK_IMG_Load(image_t *image, byte *pic)
{
    if (image < r_images || image >= r_images + MAX_RIMAGES)
        return;

    unsigned slot = (unsigned)(image - r_images) + 1;
    bool nearest = (image->flags & IF_NEAREST) || image->type == IT_FONT;
    bool repeat = (image->flags & IF_REPEAT) != 0;

    bool mipmap = (image->type == IT_WALL || image->type == IT_SKIN || image->type == IT_SPRITE);

    if (!VK_UploadTextureSlot(slot, image->upload_width, image->upload_height, pic, nearest, repeat, mipmap))
        return;

    image->texnum = slot;
    image->sl = 0.0f;
    image->sh = 1.0f;
    image->tl = 0.0f;
    image->th = 1.0f;

    /* Check if any pixel has alpha < 255 */
    const byte *p = pic;
    size_t count = (size_t)image->upload_width * image->upload_height;
    for (size_t i = 0; i < count; i++, p += 4) {
        if (p[3] < 255) {
            image->flags |= IF_TRANSPARENT;
            break;
        }
    }
}

void VK_IMG_Unload(image_t *image)
{
    if (image->texnum) {
        free_tex_slot(image->texnum);
        image->texnum = 0;
        image->texnum2 = 0;
    }
}

void VK_UpdateRawTexture(int pic_w, int pic_h, const uint32_t *pic)
{
    VK_UploadTextureSlot(VK_TEXNUM_RAW, (uint32_t)pic_w, (uint32_t)pic_h, pic, false, false, false);
}

VkDescriptorSet VK_GetTextureDescriptor(unsigned texnum)
{
    if (texnum > 0 && texnum < VK_TOTAL_TEX_SLOTS && vk_textures[texnum].used)
        return vk_textures[texnum].desc_set;
    return vk_textures[VK_TEXNUM_WHITE].desc_set;
}
