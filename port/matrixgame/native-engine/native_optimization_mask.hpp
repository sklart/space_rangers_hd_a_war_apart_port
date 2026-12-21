// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <string_view>
#include <utility>

namespace srhd_awa::matrixgame::platform3g {
using OptimizationBits=std::uint64_t;
inline constexpr OptimizationBits ContiguousVertexProof = 1u << 0;
inline constexpr OptimizationBits ReuseTargetImages = 1u << 1;
inline constexpr OptimizationBits ReserveCommandOwners = 1u << 2;
inline constexpr OptimizationBits DrawLimitSdkFlush = 1u << 3;
inline constexpr OptimizationBits InvalidateOnlyDirtyUploads = 1u << 4;
inline constexpr OptimizationBits ReuseFragmentBindings = 1u << 5;
inline constexpr OptimizationBits CacheIndexedGeometry = 1u << 6;
inline constexpr OptimizationBits SplitAtUploadThreshold = 1u << 7;
inline constexpr OptimizationBits ReuseIndexedValidation = 1u << 8;
inline constexpr OptimizationBits ReuseDrawArena = 1u << 9;
inline constexpr OptimizationBits CacheVertexProcessing = 1u << 10;
inline constexpr OptimizationBits UseBattleArenaLimit = 1u << 11;
inline constexpr OptimizationBits KeepResidentGeometry = 1u << 12;
inline constexpr OptimizationBits CompactUniforms = 1u << 13;
inline constexpr OptimizationBits ReuseGammaPackets = 1u << 14;
inline constexpr OptimizationBits AdaptiveEarlySubmission = 1u << 15;
inline constexpr OptimizationBits CompactDrawUploads = 1u << 16;
inline constexpr OptimizationBits SpecializeMaterial = 1u << 17;
inline constexpr OptimizationBits SkipIdentityGamma = 1u << 18;
inline constexpr OptimizationBits PackVertices = 1u << 19;
inline constexpr OptimizationBits SelectVisibilityBarriers = 1u << 20;
inline constexpr OptimizationBits ReusePreparedState = 1u << 21;
inline constexpr OptimizationBits TrimTextureStages = 1u << 22;
inline constexpr OptimizationBits CompactUvLayout = 1u << 23;
inline constexpr unsigned AssociativeGeometry=1u<<24;
inline constexpr unsigned FusedIndexedGather=1u<<25;
inline constexpr unsigned UniformHistory=1u<<26;
inline constexpr unsigned DescriptorHistory=1u<<27;
inline constexpr unsigned OpportunisticSubmission=1u<<28;
inline constexpr unsigned CachedPrimaryTargets=1u<<29;
inline constexpr unsigned ReuseIndexedVertexStorage=1u<<30;
inline constexpr unsigned CachedDrawValidation=1u<<31;
inline constexpr OptimizationBits RepeatedSmallResidentMeshes=OptimizationBits{1}<<32;
inline constexpr OptimizationBits ReuseDecodedVertexRanges=OptimizationBits{1}<<33;
inline constexpr OptimizationBits RetainCombinerOnFactorChange=OptimizationBits{1}<<34;
inline constexpr OptimizationBits SplitColorCommands=OptimizationBits{1}<<35;
inline constexpr OptimizationBits SampledSamplerKeys=OptimizationBits{1}<<36;
inline constexpr OptimizationBits FixedUvVertexUpload=OptimizationBits{1}<<37;
inline constexpr OptimizationBits ExtendedImageHistory=OptimizationBits{1}<<38;
inline constexpr OptimizationBits ReusePreparedLights=OptimizationBits{1}<<39;
inline constexpr OptimizationBits PreparedRasterViewport=OptimizationBits{1}<<40;
inline constexpr OptimizationBits CachedSamplerValidation=OptimizationBits{1}<<41;
inline constexpr OptimizationBits TextureLockSummary=OptimizationBits{1}<<42;
inline constexpr OptimizationBits PackedUploadSections=OptimizationBits{1}<<43;
inline constexpr OptimizationBits EmptyImageSet=OptimizationBits{1}<<44;
inline constexpr OptimizationBits BlockIndexValidation=OptimizationBits{1}<<45;
inline constexpr OptimizationBits PreparedFillMode=OptimizationBits{1}<<46;
inline constexpr OptimizationBits PreparedVertexPacking=OptimizationBits{1}<<47;
inline constexpr OptimizationBits CompactResidentGeometry=OptimizationBits{1}<<48;
inline constexpr OptimizationBits ReuseGeometryCacheSlot=OptimizationBits{1}<<49;
inline constexpr OptimizationBits CompactImageDescriptors=OptimizationBits{1}<<50;
inline constexpr OptimizationBits SplitStencilCommands=OptimizationBits{1}<<51;
inline constexpr OptimizationBits ReusePreparedFog=OptimizationBits{1}<<52;
inline constexpr OptimizationBits AssociativeDecodedGeometry=OptimizationBits{1}<<53;
inline constexpr OptimizationBits EarlierSubmissionOnGpuWait=OptimizationBits{1}<<54;
inline constexpr OptimizationBits BattleCoreOptions =
    ContiguousVertexProof | ReuseTargetImages | ReserveCommandOwners | DrawLimitSdkFlush |
    InvalidateOnlyDirtyUploads | ReuseFragmentBindings | CacheIndexedGeometry | ReuseIndexedValidation |
    ReuseDrawArena | CacheVertexProcessing | UseBattleArenaLimit | KeepResidentGeometry | CompactUniforms |
    ReuseGammaPackets | AdaptiveEarlySubmission | CompactDrawUploads | SpecializeMaterial |
    SkipIdentityGamma | PackVertices | SelectVisibilityBarriers | ReusePreparedState | TrimTextureStages |
    CompactUvLayout;
inline constexpr OptimizationBits BenchmarkControlOptions = BattleCoreOptions |
    AssociativeGeometry | FusedIndexedGather | UniformHistory | DescriptorHistory |
    OpportunisticSubmission | CachedPrimaryTargets | ReuseIndexedVertexStorage | CachedDrawValidation |
    RepeatedSmallResidentMeshes | ReuseDecodedVertexRanges | RetainCombinerOnFactorChange |
    SplitColorCommands | SampledSamplerKeys | FixedUvVertexUpload | ExtendedImageHistory |
    ReusePreparedLights | PreparedRasterViewport | CachedSamplerValidation | TextureLockSummary |
    PackedUploadSections | EmptyImageSet | BlockIndexValidation | PreparedFillMode | PreparedVertexPacking |
    CompactResidentGeometry | ReuseGeometryCacheSlot;
inline constexpr OptimizationBits ReleaseBattleOptions = BenchmarkControlOptions |
    CompactImageDescriptors | SplitStencilCommands | ReusePreparedFog |
    AssociativeDecodedGeometry | EarlierSubmissionOnGpuWait;
// Older device builds masked requests to the lowest 24 bits on entry to a battle.
inline constexpr OptimizationBits BenchmarkReferenceOptions = BattleCoreOptions;

enum class RendererProfile { Release, BenchmarkControl, BenchmarkReference };
constexpr OptimizationBits BattleOptions(RendererProfile profile) noexcept {
    switch (profile) {
    case RendererProfile::BenchmarkControl: return BenchmarkControlOptions;
    case RendererProfile::BenchmarkReference: return BenchmarkReferenceOptions;
    case RendererProfile::Release: return ReleaseBattleOptions;
    }
    return ReleaseBattleOptions;
}

constexpr RendererProfile ParseBenchmarkProfile(std::string_view setting) noexcept {
    if (setting.starts_with('1')) return RendererProfile::BenchmarkControl;
    const auto last = setting.find_last_not_of("\r\n");
    if (last != std::string_view::npos && setting.substr(0, last + 1) == "reference")
        return RendererProfile::BenchmarkReference;
    return RendererProfile::Release;
}

constexpr const char* RendererProfileName(RendererProfile profile) noexcept {
    switch (profile) {
    case RendererProfile::BenchmarkControl: return "benchmark-control";
    case RendererProfile::BenchmarkReference: return "benchmark-reference";
    case RendererProfile::Release: return "release";
    }
    return "release";
}

class NativeOptimizationMask {
    OptimizationBits mask_;
public:
    explicit constexpr NativeOptimizationMask(OptimizationBits initial)noexcept:mask_(initial){}
    constexpr operator OptimizationBits()const noexcept{return mask_;}
    // The draw scope restores the exact previous value. Feature checks ignore
    // unassigned bits without discarding newer features at this boundary.
    constexpr OptimizationBits Exchange(OptimizationBits next)noexcept{return std::exchange(mask_,next);}
};
}
