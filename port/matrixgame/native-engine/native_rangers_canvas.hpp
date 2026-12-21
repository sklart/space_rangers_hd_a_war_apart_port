// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <memory>
namespace srhd_awa::matrixgame {
namespace platform3g {class DekoDevice;}
// Owns a managed RGB565 texture and a scoped renderer_platform registration.
// The real DekoDevice must outlive this object and every synchronous UI present.
class NativeRangersCanvas {
public:
 explicit NativeRangersCanvas(platform3g::DekoDevice&, bool arcade_gpu_polygons = false, bool campaign_gpu_planets = false, bool campaign_gpu_alpha = false, bool campaign_gpu_sprites = false, bool campaign_gpu_frame = false, bool campaign_gpu_ui = false);
 ~NativeRangersCanvas();
 NativeRangersCanvas(const NativeRangersCanvas&)=delete;
 NativeRangersCanvas& operator=(const NativeRangersCanvas&)=delete;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
