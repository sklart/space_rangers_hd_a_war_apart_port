// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <deko3d.hpp>
#include <span>
#include "../native-engine/native_texture.hpp"
#include "../native-engine/texture_residency.hpp"
namespace srhd_awa::matrixgame::native_texture {
// Owns real image-capable backing, shared by all live image versions.
class DekoTextureStore {
public:
    struct Arena;
    struct ResidentImage final:Image {
        std::shared_ptr<Arena> arena;
        Residency::Range range{};
        std::uint32_t width{}, height{}, format{};
        dk::Image image;
        dk::ImageDescriptor descriptor;
        ~ResidentImage();
    };
    DekoTextureStore(DkDevice,DkQueue,std::uint32_t reserved_bytes);
    std::shared_ptr<Image> Upload(const Texture&,std::span<const std::byte> canvas_pixels={},int canvas_pitch=0,DkGpuAddr direct_source=DK_GPU_ADDR_INVALID);
    std::shared_ptr<ResidentImage> AllocateTarget(std::uint32_t,std::uint32_t,std::uint32_t);
    std::vector<std::byte> ReadImage(const dk::Image&,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t level=0);
    void WriteImage(const dk::Image&,std::uint32_t,std::uint32_t,std::uint32_t,std::span<const std::byte>,std::uint32_t level=0);
    std::uint64_t Available()const noexcept;
    std::uint64_t Free()const noexcept;
    std::uint64_t Capacity()const noexcept;
    bool HasFailedTransfer()const noexcept{return bool(failed_staging_) || bool(failed_image_);}
private:
    dk::UniqueMemBlock AcquireSurfaceStaging(std::uint64_t bytes);
    void CacheSurfaceStaging(dk::UniqueMemBlock& staging);
    void SubmitAndWait(dk::UniqueMemBlock&,const char* lost,const char* failed,
                       const std::shared_ptr<ResidentImage>& destination={});
    DkDevice device_;DkQueue queue_;
    std::shared_ptr<Arena> arena_;
    dk::UniqueMemBlock command_memory_;
    // Available for another canvas upload only after a successful queue wait.
    dk::UniqueMemBlock canvas_staging_;
    // Synchronous offscreen read/write transfers share one bounded staging block.
    dk::UniqueMemBlock surface_staging_;
    // A failed queue wait is not a completion proof. Queue owner must destroy
    // that channel before this store, keeping these submitted bytes alive.
    dk::UniqueMemBlock failed_staging_;
    std::shared_ptr<ResidentImage> failed_image_;
    // Members are destroyed in reverse order: command backing outlives its user.
    dk::UniqueCmdBuf commands_;
};
}
