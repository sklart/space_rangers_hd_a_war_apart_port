// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_loop_switch.hpp"
#include "MatrixMap.hpp"
#include "MatrixMapStatic.hpp"
#include "Form.hpp"
#include "diagnostics.hpp"
#include "native_frame_profiler.hpp"
#include <switch.h>
#include <cstdio>
namespace srhd_awa::matrixgame::native_loop {
namespace diagnostics = srhd_awa::platform::diagnostics;

void SwitchBackend::BeginRun() noexcept {
    report_window_.Reset();
    last_input_pump_.reset();
    reported_mask_ = false;
    frame_profiler::Reset();
    diagnostics::Event(diagnostics::Category::MatrixGame, diagnostics::Level::Info, "battle_loop_started");
}

void SwitchBackend::EndRun(bool interrupted) noexcept {
    if (interrupted)
        diagnostics::Event(diagnostics::Category::MatrixGame, diagnostics::Level::Error, "battle_loop_interrupted");
    else
        diagnostics::Event(diagnostics::Category::MatrixGame, diagnostics::Level::Info, "battle_loop_finished");
}

void SwitchBackend::Pump(){
    window_.Update();
    if(window_.Drawable())last_input_pump_=profile_clock::Now();
    else last_input_pump_.reset();
}
void SwitchBackend::Idle(){svcSleepThread(YieldType_WithoutCoreMigration);}
void SwitchBackend::Draw(CForm& form){
    // The original form skips Draw while its recovery has not recreated video
    // resources. Do not acquire a display image in that state.
    if(!(g_MatrixMap->m_Flags&MMFLAG_VIDEO_RESOURCES_READY)){form.Draw();return;}
    struct OptimizationScope {
        platform3g::DekoDevice& device;
        std::optional<std::uint64_t> previous;
        ~OptimizationScope(){if(previous)device.ExchangeOptimizationMask(*previous);}
    } optimization{device_,battle_mask_?std::optional{device_.ExchangeOptimizationMask(*battle_mask_)}:std::nullopt};
    if(battle_mask_ && !reported_mask_){
        std::fprintf(stderr,"[MATRIX_OPT] battle_mask=%llu requested_battle_mask=%llu\n",
            static_cast<unsigned long long>(device_.OptimizationMask()),static_cast<unsigned long long>(*battle_mask_));
        reported_mask_=true;
    }
    struct DrawFlushScope {
        platform3g::DekoDevice& device;
        explicit DrawFlushScope(platform3g::DekoDevice& d):device(d){device.SetDrawDrainSdkFlush(true);}
        ~DrawFlushScope(){device.SetDrawDrainSdkFlush(false);}
    } flush_scope{device_};
    struct Rollback {
        platform3g::DekoDevice& device;
        ~Rollback(){const auto result=device.AbortNativeFrame();if(result)std::fprintf(stderr,"native loop frame rollback failed: %08x\n",unsigned(result));}
    } rollback{device_};
    device_.AcquireNativeFrame();
    form.Draw(); // Original Clear/BeginScene/map.Draw/EndScene/Present.
    const auto completed=profile_clock::Now();
    if(last_input_pump_){
        frame_profiler::Observe(frame_profiler::Component::InputPumpToDrawComplete,
            profile_clock::ElapsedMicroseconds(*last_input_pump_,completed));
        last_input_pump_.reset();
    }
    const auto sample = report_window_.ObserveFrame(completed);
    if (sample.status == FrameReportWindow::Status::Started) {
        frame_profiler::Reset();
        report_base_ = device_.Diagnostics();
    } else if (sample.status == FrameReportWindow::Status::Complete) {
        ReportFrameCounters(sample);
    }
}

void SwitchBackend::ReportFrameCounters(FrameReportWindow::Sample sample) {
    frame_profiler::Report(sample.milliseconds);
    u64 memory_used = 0, memory_total = 0;
    const auto used_result = svcGetInfo(&memory_used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    const auto total_result = svcGetInfo(&memory_total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    const auto& camera = g_MatrixMap->m_Camera;
    const auto& center = camera.GetFrustumCenter();
    std::fprintf(stderr, "[MATRIX_SCENE] visible_objects=%d camera=%.2f,%.2f,%.2f angles=%.3f,%.3f used_bytes=%llu total_bytes=%llu used_result=%u total_result=%u\n",
        CMatrixMapStatic::GetVisObjCnt(),
        double(center.x), double(center.y), double(center.z), double(camera.GetAngleX()), double(camera.GetAngleZ()),
        static_cast<unsigned long long>(memory_used), static_cast<unsigned long long>(memory_total),
        unsigned(used_result), unsigned(total_result));
    const auto d = device_.Diagnostics();
    const auto& b = report_base_;
    std::fprintf(stderr,"[MATRIX_GPU] window_ms=%lld frames=%llu draws=%llu drains=%llu arena_fills=%llu arena_fallbacks=%llu submissions=%llu explicit_flushes=%llu vertex_layout_reuses=%llu viewport_reuses=%llu scissor_reuses=%llu multisample_reuses=%llu sampler_descriptor_reuses=%llu sampler_set_reuses=%llu sampler_slices_omitted=%llu sampler_bind_reuses=%llu image_descriptor_reuses=%llu image_set_reuses=%llu image_bind_reuses=%llu material_binding_reuses=%llu raster_reuses=%llu color_reuses=%llu line_reuses=%llu depth_reuses=%llu draw_cpu_us=%llu decode_us=%llu encode_us=%llu batch_wait_us=%llu present_wait_us=%llu acquire_wait_us=%llu abort_wait_us=%llu\n",
        static_cast<long long>(sample.milliseconds), static_cast<unsigned long long>(sample.frames),
        (unsigned long long)(d.recorded_draws-b.recorded_draws),(unsigned long long)(d.batch_drains-b.batch_drains),(unsigned long long)(d.upload_arena_fills-b.upload_arena_fills),(unsigned long long)(d.upload_arena_fallbacks-b.upload_arena_fallbacks),
        (unsigned long long)(d.queue_submissions-b.queue_submissions),(unsigned long long)(d.batch_explicit_flush_calls-b.batch_explicit_flush_calls),
        (unsigned long long)(d.vertex_layout_reuses-b.vertex_layout_reuses),(unsigned long long)(d.viewport_reuses-b.viewport_reuses),(unsigned long long)(d.scissor_reuses-b.scissor_reuses),(unsigned long long)(d.multisample_reuses-b.multisample_reuses),(unsigned long long)(d.sampler_descriptor_reuses-b.sampler_descriptor_reuses),(unsigned long long)(d.sampler_set_reuses-b.sampler_set_reuses),(unsigned long long)(d.sampler_slices_omitted-b.sampler_slices_omitted),(unsigned long long)(d.sampler_bind_reuses-b.sampler_bind_reuses),(unsigned long long)(d.image_descriptor_reuses-b.image_descriptor_reuses),(unsigned long long)(d.image_set_reuses-b.image_set_reuses),(unsigned long long)(d.image_bind_reuses-b.image_bind_reuses),(unsigned long long)(d.material_binding_reuses-b.material_binding_reuses),(unsigned long long)(d.raster_reuses-b.raster_reuses),(unsigned long long)(d.color_reuses-b.color_reuses),(unsigned long long)(d.line_reuses-b.line_reuses),(unsigned long long)(d.depth_reuses-b.depth_reuses),(unsigned long long)(d.draw_cpu.us-b.draw_cpu.us),
        (unsigned long long)(d.vertex_decode.us-b.vertex_decode.us),(unsigned long long)(d.command_encode.us-b.command_encode.us),
        (unsigned long long)(d.batch_gpu_wait.us-b.batch_gpu_wait.us),(unsigned long long)(d.present_gpu_wait.us-b.present_gpu_wait.us),
        (unsigned long long)(d.acquire_gpu_wait.us-b.acquire_gpu_wait.us),(unsigned long long)(d.abort_gpu_wait.us-b.abort_gpu_wait.us));
    for(std::size_t i=1;i<d.batch_wait_by_cause.size();++i){
        const auto& current=d.batch_wait_by_cause[i].wait;const auto& previous=b.batch_wait_by_cause[i].wait;
        if(current.calls!=previous.calls)std::fprintf(stderr,"[MATRIX_GPU_CAUSE] cause=%s calls=%llu wait_us=%llu\n",
            platform3g::BatchWaitNames[i],(unsigned long long)(current.calls-previous.calls),
            (unsigned long long)(current.us-previous.us));
    }
    std::fprintf(stderr,"[MATRIX_GPU_QUEUE] deferred=%llu fence_waits=%llu fence_wait_us=%llu batch_waits=%llu present_waits=%llu acquire_waits=%llu draw_l2_invalidations=%llu fragment_uniform_reuses=%llu geometry_reuses=%llu arena_slice_bytes=%llu peak_batch_bytes=%llu pool_bytes=%llu early_submissions=%llu geometry_validations_reused=%llu decoded_geometry_hits=%llu decoded_geometry_hit_bytes=%llu\n",
        (unsigned long long)(d.deferred_submissions-b.deferred_submissions),
        (unsigned long long)(d.deferred_gpu_wait.calls-b.deferred_gpu_wait.calls),
        (unsigned long long)(d.deferred_gpu_wait.us-b.deferred_gpu_wait.us),
        (unsigned long long)(d.batch_gpu_wait.calls-b.batch_gpu_wait.calls),
        (unsigned long long)(d.present_gpu_wait.calls-b.present_gpu_wait.calls),
        (unsigned long long)(d.acquire_gpu_wait.calls-b.acquire_gpu_wait.calls),
        (unsigned long long)(d.draw_l2_invalidations-b.draw_l2_invalidations),
        (unsigned long long)(d.fragment_uniform_reuses-b.fragment_uniform_reuses),
        (unsigned long long)(d.geometry_reuses-b.geometry_reuses),
        (unsigned long long)(d.arena_slice_bytes-b.arena_slice_bytes),
        (unsigned long long)d.max_live_draw_bytes,
        (unsigned long long)d.block_pool_bytes,
        (unsigned long long)(d.early_submissions-b.early_submissions),
        (unsigned long long)(d.geometry_validations_reused-b.geometry_validations_reused),
        (unsigned long long)(d.decoded_geometry_hits-b.decoded_geometry_hits),
        (unsigned long long)(d.decoded_geometry_hit_bytes-b.decoded_geometry_hit_bytes));
    std::fprintf(stderr,"[MATRIX_GPU_REUSE] resident_geometry_draws=%llu resident_geometry_hits=%llu uniform_slices_omitted=%llu geometry_bind_reuses=%llu gamma_packet_reuses=%llu image_slices_omitted=%llu fragment_only_uploads=%llu upload_free_draws=%llu\n",
        (unsigned long long)(d.resident_geometry_draws-b.resident_geometry_draws),
        (unsigned long long)(d.resident_geometry_hits-b.resident_geometry_hits),
        (unsigned long long)(d.uniform_slices_omitted-b.uniform_slices_omitted),
        (unsigned long long)(d.geometry_bind_reuses-b.geometry_bind_reuses),
        (unsigned long long)(d.gamma_packet_reuses-b.gamma_packet_reuses),
        (unsigned long long)(d.image_slices_omitted-b.image_slices_omitted),
        (unsigned long long)(d.fragment_only_uploads-b.fragment_only_uploads),
        (unsigned long long)(d.upload_free_draws-b.upload_free_draws));
    std::fprintf(stderr,"[MATRIX_GPU_SHADER] single_texture_draws=%llu unsampled_textures_omitted=%llu identity_gamma_frames=%llu extended_material_draws=%llu\n",
        (unsigned long long)(d.single_texture_draws-b.single_texture_draws),
        (unsigned long long)(d.unsampled_textures_omitted-b.unsampled_textures_omitted),
        (unsigned long long)(d.identity_gamma_frames-b.identity_gamma_frames),
        (unsigned long long)(d.extended_material_draws-b.extended_material_draws));
    std::fprintf(stderr,"[MATRIX_GPU_TRANSPORT] packed_vertex_bytes_saved=%llu shader_invalidations_omitted=%llu descriptor_invalidations_omitted=%llu short_vertex_uploads=%llu\n",
        (unsigned long long)(d.packed_vertex_bytes_saved-b.packed_vertex_bytes_saved),
        (unsigned long long)(d.shader_invalidations_omitted-b.shader_invalidations_omitted),
        (unsigned long long)(d.descriptor_invalidations_omitted-b.descriptor_invalidations_omitted),
        (unsigned long long)(d.short_vertex_uploads-b.short_vertex_uploads));
    std::fprintf(stderr,"[MATRIX_GPU_CPU] draw_state_checks=%llu draw_state_us=%llu fused_index_draws=%llu fused_index_elements=%llu early_after_drain=%llu primary_target_fast_hits=%llu indexed_vertex_defaults_omitted=%llu cached_draw_rule_checks=%llu\n",
        (unsigned long long)(d.state_validation.calls-b.state_validation.calls),
        (unsigned long long)(d.state_validation.us-b.state_validation.us),
        (unsigned long long)(d.fused_index_draws-b.fused_index_draws),
        (unsigned long long)(d.fused_index_elements-b.fused_index_elements),
        (unsigned long long)(d.early_after_drain-b.early_after_drain),
        (unsigned long long)(d.primary_target_fast_hits-b.primary_target_fast_hits),
        (unsigned long long)(d.indexed_vertex_defaults_omitted-b.indexed_vertex_defaults_omitted),
        (unsigned long long)(d.cached_draw_rule_checks-b.cached_draw_rule_checks));
    std::fprintf(stderr,"[MATRIX_GPU_RESIDENT] small_resident_hits=%llu small_resident_draws=%llu decoded_vertex_range_hits=%llu decoded_vertex_range_hit_bytes=%llu\n",
        (unsigned long long)(d.small_resident_hits-b.small_resident_hits),
        (unsigned long long)(d.small_resident_draws-b.small_resident_draws),
        (unsigned long long)(d.decoded_vertex_range_hits-b.decoded_vertex_range_hits),
        (unsigned long long)(d.decoded_vertex_range_hit_bytes-b.decoded_vertex_range_hit_bytes));
    std::fprintf(stderr,"[MATRIX_GPU_STATE] color_commands_omitted=%llu sampler_key_slots_omitted=%llu\n",
        (unsigned long long)(d.color_commands_omitted-b.color_commands_omitted),
        (unsigned long long)(d.sampler_key_slots_omitted-b.sampler_key_slots_omitted));
    report_base_ = d;
}
}
