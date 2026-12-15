/*
 * Copyright (c) 2026, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Adapted from Skia's VulkanAMDMemoryAllocator (Copyright 2018 Google LLC,
// BSD-3-Clause), which is no longer reachable through Skia's public API.

#define AK_DONT_REPLACE_STD

#include <AK/Assertions.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <Compositor/SkiaVulkanMemoryAllocator.h>
#include <gpu/vk/VulkanTypes.h>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

namespace Gfx {

class SkiaVulkanMemoryAllocator final : public skgpu::VulkanMemoryAllocator {
public:
    AK_ALLOC_WITH_KMALLOC;

    SkiaVulkanMemoryAllocator(VmaAllocator allocator, [[maybe_unused]] VkDevice device)
        : m_allocator(allocator)
#ifdef AK_OS_ANDROID
        , m_device(device)
#endif
    {
    }

    ~SkiaVulkanMemoryAllocator() override
    {
#ifdef AK_OS_ANDROID
        for (auto const& entry : m_image_pools)
            vmaDestroyPool(m_allocator, entry.pool);
        for (auto const& entry : m_staging_pools)
            vmaDestroyPool(m_allocator, entry.pool);
#endif
        vmaDestroyAllocator(m_allocator);
    }

    VkResult allocateImageMemory(VkImage image, uint32_t allocation_property_flags, skgpu::VulkanBackendMemory* backend_memory) override
    {
        VmaAllocationCreateInfo info = {};
        info.usage = VMA_MEMORY_USAGE_UNKNOWN;
        info.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

        if (allocation_property_flags & kDedicatedAllocation_AllocationPropertyFlag)
            info.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        if (allocation_property_flags & kLazyAllocation_AllocationPropertyFlag)
            info.requiredFlags |= VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
        if (allocation_property_flags & kProtected_AllocationPropertyFlag)
            info.requiredFlags |= VK_MEMORY_PROPERTY_PROTECTED_BIT;

        VmaAllocation allocation;
#ifdef AK_OS_ANDROID
        // AD-HOC: Images take their memory from large blocks, so that the surfaces of tens of MiB that scrolling makes and
        //         drops reuse memory instead of going to the driver. Nothing else needs blocks that large.
        if (!(allocation_property_flags & (kDedicatedAllocation_AllocationPropertyFlag | kLazyAllocation_AllocationPropertyFlag | kProtected_AllocationPropertyFlag))) {
            if (auto pool = image_pool_for(image, info); pool != VK_NULL_HANDLE) {
                auto in_pool = info;
                in_pool.pool = pool;
                VkResult pooled = vmaAllocateMemoryForImage(m_allocator, image, &in_pool, &allocation, nullptr);
                if (pooled == VK_SUCCESS) {
                    *backend_memory = reinterpret_cast<skgpu::VulkanBackendMemory>(allocation);
                    return pooled;
                }
                // NB: A pool does not try smaller blocks when memory is short, as the allocator's own do.
            }
        }
#endif
        VkResult result = vmaAllocateMemoryForImage(m_allocator, image, &info, &allocation, nullptr);
        if (result == VK_SUCCESS)
            *backend_memory = reinterpret_cast<skgpu::VulkanBackendMemory>(allocation);
        return result;
    }

    VkResult allocateBufferMemory(VkBuffer buffer, BufferUsage usage, uint32_t allocation_property_flags, skgpu::VulkanBackendMemory* backend_memory) override
    {
        VmaAllocationCreateInfo info = {};
        info.usage = VMA_MEMORY_USAGE_UNKNOWN;

        switch (usage) {
        case BufferUsage::kGpuOnly:
            info.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            break;
        case BufferUsage::kCpuWritesGpuReads:
            info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            info.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            break;
        case BufferUsage::kTransfersFromCpuToGpu:
            info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            break;
        case BufferUsage::kTransfersFromGpuToCpu:
            info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            info.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
            break;
        }

        if (allocation_property_flags & kDedicatedAllocation_AllocationPropertyFlag)
            info.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        if ((allocation_property_flags & kLazyAllocation_AllocationPropertyFlag) && usage == BufferUsage::kGpuOnly)
            info.preferredFlags |= VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
        if (allocation_property_flags & kPersistentlyMapped_AllocationPropertyFlag) {
            VERIFY(usage != BufferUsage::kGpuOnly);
            info.flags |= VMA_ALLOCATION_CREATE_MAPPED_BIT;
        }
        if (allocation_property_flags & kProtected_AllocationPropertyFlag)
            info.requiredFlags |= VK_MEMORY_PROPERTY_PROTECTED_BIT;

        VmaAllocation allocation;
#ifdef AK_OS_ANDROID
        // AD-HOC: The staging buffers of image uploads are a few MiB, over half of a 4 MiB block, so each one got memory of its
        //         own from the driver, some 16 ms on a Mali, in the middle of a scroll the first time an image is drawn.
        if (usage == BufferUsage::kTransfersFromCpuToGpu && !(allocation_property_flags & (kDedicatedAllocation_AllocationPropertyFlag | kProtected_AllocationPropertyFlag))) {
            if (auto pool = staging_pool_for(buffer, info); pool != VK_NULL_HANDLE) {
                auto in_pool = info;
                in_pool.pool = pool;
                VkResult pooled = vmaAllocateMemoryForBuffer(m_allocator, buffer, &in_pool, &allocation, nullptr);
                if (pooled == VK_SUCCESS) {
                    *backend_memory = reinterpret_cast<skgpu::VulkanBackendMemory>(allocation);
                    return pooled;
                }
            }
        }
#endif
        VkResult result = vmaAllocateMemoryForBuffer(m_allocator, buffer, &info, &allocation, nullptr);
        if (result == VK_SUCCESS)
            *backend_memory = reinterpret_cast<skgpu::VulkanBackendMemory>(allocation);
        return result;
    }

    void freeMemory(skgpu::VulkanBackendMemory const& memory_handle) override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        vmaFreeMemory(m_allocator, allocation);
    }

    void getAllocInfo(skgpu::VulkanBackendMemory const& memory_handle, skgpu::VulkanAlloc* alloc) const override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        VmaAllocationInfo vma_info;
        vmaGetAllocationInfo(m_allocator, allocation, &vma_info);

        VkMemoryPropertyFlags memory_flags;
        vmaGetMemoryTypeProperties(m_allocator, vma_info.memoryType, &memory_flags);

        uint32_t flags = 0;
        if (memory_flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
            flags |= skgpu::VulkanAlloc::kMappable_Flag;
        if (!(memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            flags |= skgpu::VulkanAlloc::kNoncoherent_Flag;
        if (memory_flags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)
            flags |= skgpu::VulkanAlloc::kLazilyAllocated_Flag;

        alloc->fMemory = vma_info.deviceMemory;
        alloc->fOffset = vma_info.offset;
        alloc->fSize = vma_info.size;
        alloc->fFlags = flags;
        alloc->fBackendMemory = memory_handle;
    }

    VkResult mapMemory(skgpu::VulkanBackendMemory const& memory_handle, void** data) override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        return vmaMapMemory(m_allocator, allocation, data);
    }

    void unmapMemory(skgpu::VulkanBackendMemory const& memory_handle) override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        vmaUnmapMemory(m_allocator, allocation);
    }

    VkResult flushMemory(skgpu::VulkanBackendMemory const& memory_handle, VkDeviceSize offset, VkDeviceSize size) override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        return vmaFlushAllocation(m_allocator, allocation, offset, size);
    }

    VkResult invalidateMemory(skgpu::VulkanBackendMemory const& memory_handle, VkDeviceSize offset, VkDeviceSize size) override
    {
        auto allocation = reinterpret_cast<VmaAllocation>(memory_handle);
        return vmaInvalidateAllocation(m_allocator, allocation, offset, size);
    }

    std::pair<uint64_t, uint64_t> totalAllocatedAndUsedMemory() const override
    {
        VmaTotalStatistics stats;
        vmaCalculateStatistics(m_allocator, &stats);
        return { stats.total.statistics.blockBytes, stats.total.statistics.allocationBytes };
    }

private:
    VmaAllocator m_allocator { VK_NULL_HANDLE };

#ifdef AK_OS_ANDROID
    // Android's drivers are slow to allocate memory, a 128 MiB allocation taking some 35 ms on an Adreno 740, and an
    // allocation of more than half a block gets memory of its own, which goes back to the driver as soon as it is
    // freed. Blocks of this size are for the images only: the allocator keeps one block that has emptied for each pool,
    // so giving every kind of memory such blocks held some 300 MB while idle that the images did not need.
    static constexpr VkDeviceSize image_block_size = 128 * 1024 * 1024;

    // The pool of the images that go in a memory type, made when the first one does.
    VmaPool image_pool_for(VkImage image, VmaAllocationCreateInfo const& info)
    {
        VkMemoryRequirements requirements;
        vkGetImageMemoryRequirements(m_device, image, &requirements);

        uint32_t memory_type_index = 0;
        if (vmaFindMemoryTypeIndex(m_allocator, requirements.memoryTypeBits, &info, &memory_type_index) != VK_SUCCESS)
            return VK_NULL_HANDLE;

        for (auto const& entry : m_image_pools) {
            if (entry.memory_type_index == memory_type_index)
                return entry.pool;
        }

        VmaPoolCreateInfo pool_info = {};
        pool_info.memoryTypeIndex = memory_type_index;
        pool_info.blockSize = image_block_size;
        VmaPool pool = VK_NULL_HANDLE;
        if (vmaCreatePool(m_allocator, &pool_info, &pool) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        m_image_pools.append({ memory_type_index, pool });
        return pool;
    }

    static constexpr VkDeviceSize staging_block_size = 32 * 1024 * 1024;

    VmaPool staging_pool_for(VkBuffer buffer, VmaAllocationCreateInfo const& info)
    {
        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(m_device, buffer, &requirements);

        uint32_t memory_type_index = 0;
        if (vmaFindMemoryTypeIndex(m_allocator, requirements.memoryTypeBits, &info, &memory_type_index) != VK_SUCCESS)
            return VK_NULL_HANDLE;

        for (auto const& entry : m_staging_pools) {
            if (entry.memory_type_index == memory_type_index)
                return entry.pool;
        }

        VmaPoolCreateInfo pool_info = {};
        pool_info.memoryTypeIndex = memory_type_index;
        pool_info.blockSize = staging_block_size;
        VmaPool pool = VK_NULL_HANDLE;
        if (vmaCreatePool(m_allocator, &pool_info, &pool) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        m_staging_pools.append({ memory_type_index, pool });
        return pool;
    }

    struct ImagePool {
        uint32_t memory_type_index { 0 };
        VmaPool pool { VK_NULL_HANDLE };
    };
    VkDevice m_device { VK_NULL_HANDLE };
    Vector<ImagePool> m_image_pools;
    Vector<ImagePool> m_staging_pools;
#endif
};

sk_sp<skgpu::VulkanMemoryAllocator> create_skia_vulkan_memory_allocator(VulkanContext const& vulkan_context)
{
    VmaVulkanFunctions functions = {};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo info = {};
    // Skia only ever accesses the memory allocator from the thread that owns the GrDirectContext,
    // so internal locking can be skipped.
    info.flags = VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT | VMA_ALLOCATOR_CREATE_KHR_DEDICATED_ALLOCATION_BIT;
    info.physicalDevice = vulkan_context.physical_device;
    info.device = vulkan_context.logical_device;
    info.instance = vulkan_context.instance;
    info.vulkanApiVersion = vulkan_context.api_version;
    // An allocation larger than half a block gets memory of its own, which goes back to the driver when it is freed.
    // Smaller ones share blocks, and a block lasts as long as anything in it, so a few small textures that live long
    // keep the blocks that freed tiles shared with them. With blocks of 4 MiB that held 10 to 20 MiB of unused memory.
    // AD-HOC: Android keeps blocks of 4 MiB, as making GPU memory anew costs frames tens of milliseconds there. It also
    //         has pools of larger blocks for images (see SkiaVulkanMemoryAllocator).
#ifdef AK_OS_ANDROID
    info.preferredLargeHeapBlockSize = 4 * 1024 * 1024;
#else
    info.preferredLargeHeapBlockSize = 1024 * 1024;
#endif
    info.pVulkanFunctions = &functions;

    VmaAllocator allocator;
    if (vmaCreateAllocator(&info, &allocator) != VK_SUCCESS)
        return nullptr;

    return sk_sp<SkiaVulkanMemoryAllocator>(new SkiaVulkanMemoryAllocator(allocator, vulkan_context.logical_device));
}

}
