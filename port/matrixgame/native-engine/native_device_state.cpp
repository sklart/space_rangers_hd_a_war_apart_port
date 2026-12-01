// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_device_state.hpp"
#include "native_state_layout.hpp"
#include "../deko/quantized_argb.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
namespace srhd_awa::matrixgame::platform3g {
namespace {
constexpr DeviceResult InvalidCall=static_cast<std::int32_t>(0x8876086cu);
constexpr DeviceResult DeviceLost=static_cast<std::int32_t>(0x88760868u);
constexpr std::array<unsigned,9> VertexRegisters{137,143,141,139,145,147,148,29,146};
constexpr std::array<unsigned,5> ExtraSamplerRegisters{4,9,11,12,13};
// Immutable serialized-ID dispatch; values still pass the original Apply/Validate.
struct SamplerLookupEntry {std::uint8_t word{},extra{};};
constexpr unsigned MaximumSamplerId=[](){unsigned n=0;for(auto id:SamplerRegisters)n=std::max(n,unsigned(id));for(auto id:ExtraSamplerRegisters)n=std::max(n,id);return n;}();
static_assert(SamplerRegisters.size()<255 && ExtraSamplerRegisters.size()<255);
constexpr auto SamplerLookup=[](){
    std::array<SamplerLookupEntry,MaximumSamplerId+1> table{};
    for(unsigned i=0;i<SamplerRegisters.size();++i){auto& entry=table[unsigned(SamplerRegisters[i])];if(entry.word || entry.extra)throw "duplicate sampler register";entry.word=std::uint8_t(i+1);}
    for(unsigned i=0;i<ExtraSamplerRegisters.size();++i){auto& entry=table[ExtraSamplerRegisters[i]];if(entry.word || entry.extra)throw "duplicate extra sampler register";entry.extra=std::uint8_t(i+1);}
    return table;
}();
constexpr unsigned MaximumRenderId=[](){unsigned n=0;for(const auto& w:NativeRenderWords)n=std::max(n,w.id);return n;}();
struct RegisterLookup {std::uint8_t word{},raster{};bool vertex{};};
static_assert(NativeRenderWords.size()<255 && RasterRegisters.size()<255);
constexpr auto RenderLookup=[](){
    std::array<RegisterLookup,MaximumRenderId+1> table{};
    for(unsigned i=0;i<NativeRenderWords.size();++i){auto& entry=table[NativeRenderWords[i].id];if(entry.word)throw "duplicate native render metadata";entry.word=std::uint8_t(i+1);}
    for(unsigned i=0;i<RasterRegisters.size();++i){auto& entry=table[unsigned(RasterRegisters[i])];if(!entry.word)throw "missing native raster metadata";entry.raster=std::uint8_t(i+1);}
    for(auto id:VertexRegisters){if(!table[id].word)throw "missing native vertex metadata";table[id].vertex=true;}
    return table;
}();
const RegisterLookup& Lookup(std::uint32_t id){
    if(id>=RenderLookup.size() || !RenderLookup[id].word)throw std::out_of_range("unknown native render register");
    return RenderLookup[id];
}
const NativeStateWord& Word(std::uint32_t id){
    return NativeRenderWords[Lookup(id).word-1];
}
constexpr bool Is(std::string_view name,std::initializer_list<std::string_view> names){return std::find(names.begin(),names.end(),name)!=names.end();}
// Keep the original serialized-ID order of logical-word validation stable.
static_assert([](){for(unsigned i=1;i<NativeRenderWords.size();++i)if(NativeRenderWords[i-1].id>=NativeRenderWords[i].id)return false;return true;}());
enum class DrawRule {None,Zero,One,Fill,FloatZero,SeparateAlpha};
constexpr auto DrawRules=[](){
    std::array<DrawRule,NativeRenderWords.size()> rules{};
    for(unsigned i=0;i<rules.size();++i){const auto n=NativeRenderWords[i].name;
        if(Is(n,{"DITHERENABLE","VERTEXBLEND","CLIPPLANEENABLE","INDEXEDVERTEXBLENDENABLE","ENABLEADAPTIVETESSELLATION","SRGBWRITEENABLE"}) || n.starts_with("WRAP"))rules[i]=DrawRule::Zero;
        else if(n=="CLIPPING")rules[i]=DrawRule::One;
        else if(n=="FILLMODE")rules[i]=DrawRule::Fill;
        else if(Is(n,{"SLOPESCALEDEPTHBIAS","DEPTHBIAS"}))rules[i]=DrawRule::FloatZero;
        else if(n=="SEPARATEALPHABLENDENABLE")rules[i]=DrawRule::SeparateAlpha;
    }return rules;
}();
constexpr auto ActiveDrawRules=[](){
    constexpr auto count=std::count_if(DrawRules.begin(),DrawRules.end(),[](auto rule){return rule!=DrawRule::None;});
    std::array<unsigned,count> active{};
    unsigned out=0;
    for(unsigned i=0;i<DrawRules.size();++i)if(DrawRules[i]!=DrawRule::None)active[out++]=i;
    return active;
}();
static_assert(ActiveDrawRules.size()<=32);
static_assert([](){
    for(auto i:ActiveDrawRules){
        const auto id=NativeRenderWords[i].id;
        if(RenderLookup[id].vertex || RenderLookup[id].raster || id==9 || id==22 || id==60)return false;
    }
    return true;
}(), "draw validation bits must depend only on canonical raw registers");
constexpr auto DrawRuleBits=[](){
    std::array<std::uint32_t,NativeRenderWords.size()> bits{};
    for(unsigned i=0;i<ActiveDrawRules.size();++i)bits[ActiveDrawRules[i]]=std::uint32_t{1}<<i;
    return bits;
}();
constexpr std::uint32_t SeparateAlphaBit=DrawRuleBits[RenderLookup[206].word-1];
static_assert(SeparateAlphaBit!=0 && DrawRules[RenderLookup[206].word-1]==DrawRule::SeparateAlpha);
constexpr bool DrawWordAllowed(DrawRule rule,std::uint32_t value){
    switch(rule){
    case DrawRule::None:return true;
    case DrawRule::SeparateAlpha:
    case DrawRule::Zero:return value==0;
    case DrawRule::One:return value==1;
    case DrawRule::Fill:return value==2 || value==3;
    case DrawRule::FloatZero:return std::bit_cast<float>(value)==0;
    }
    return false;
}
constexpr auto DefaultRejectedDrawWords=[](){
    std::uint32_t rejected=0;
    for(auto i:ActiveDrawRules)if(!DrawWordAllowed(DrawRules[i],NativeRenderWords[i].initial))
        rejected|=DrawRuleBits[i];
    return rejected;
}();
enum LogicalRule : std::uint8_t {Bool=1,Float=2,Fill=4,Fog=8,Stencil=16,Mask=32,BlendFactor=64,BlendOp=128};
constexpr auto LogicalRules=[](){
    std::array<std::uint8_t,NativeRenderWords.size()> rules{};
    for(unsigned i=0;i<rules.size();++i){const auto n=NativeRenderWords[i].name;auto& r=rules[i];
        if(Is(n,{"LASTPIXEL","DITHERENABLE","FOGENABLE","RANGEFOGENABLE","STENCILENABLE","CLIPPING","LOCALVIEWER","POINTSPRITEENABLE","POINTSCALEENABLE","MULTISAMPLEANTIALIAS","INDEXEDVERTEXBLENDENABLE","SCISSORTESTENABLE","ANTIALIASEDLINEENABLE","ENABLEADAPTIVETESSELLATION","TWOSIDEDSTENCILMODE","SRGBWRITEENABLE","SEPARATEALPHABLENDENABLE"}))r|=Bool;
        if(Is(n,{"FOGSTART","FOGEND","FOGDENSITY","POINTSIZE","POINTSIZE_MIN","POINTSIZE_MAX","POINTSCALE_A","POINTSCALE_B","POINTSCALE_C","TWEENFACTOR","SLOPESCALEDEPTHBIAS","DEPTHBIAS","MINTESSELLATIONLEVEL","MAXTESSELLATIONLEVEL","ADAPTIVETESS_X","ADAPTIVETESS_Y","ADAPTIVETESS_Z","ADAPTIVETESS_W"}))r|=Float;
        if(n=="FILLMODE")r|=Fill;if(Is(n,{"FOGTABLEMODE","FOGVERTEXMODE"}))r|=Fog;
        if((n.starts_with("STENCIL") || n.starts_with("CCW_STENCIL")) && Is(n,{"STENCILFAIL","STENCILZFAIL","STENCILPASS","STENCILFUNC","CCW_STENCILFAIL","CCW_STENCILZFAIL","CCW_STENCILPASS","CCW_STENCILFUNC"}))r|=Stencil;
        if(n.starts_with("WRAP") || n.starts_with("COLORWRITEENABLE"))r|=Mask;
        if(Is(n,{"SRCBLENDALPHA","DESTBLENDALPHA"}))r|=BlendFactor;
        if(n=="BLENDOPALPHA")r|=BlendOp;
    }return rules;
}();
void LogicalValue(const NativeStateWord& w,std::uint32_t v){
    const auto rules=LogicalRules[&w-NativeRenderWords.data()];
    if((rules&Bool) && v>1)throw std::invalid_argument("native scalar BOOL");
    if((rules&Float) && !std::isfinite(std::bit_cast<float>(v)))throw std::invalid_argument("nonfinite native scalar float");
    if(((rules&Fill) && (v<1 || v>3)) || ((rules&Fog) && v>3))throw std::invalid_argument("native scalar enum");
    if((rules&Stencil) && (v<1 || v>8))throw std::invalid_argument("native stencil enum");
    if((rules&Mask) && v>15)throw std::invalid_argument("native scalar mask");
    if((rules&BlendFactor) && (v<1 || v>17))throw std::invalid_argument("native alpha blend factor");
    if((rules&BlendOp) && (v<1 || v>5))throw std::invalid_argument("native alpha blend operation");
}
}
NativeRenderRegisters::NativeRenderRegisters()noexcept:rejected_draw_words_(DefaultRejectedDrawWords){
    for(unsigned i=0;i<NativeRenderWords.size();++i)words_[i]=NativeRenderWords[i].initial;
}
NativeRenderRegisters::Map& NativeRenderRegisters::Diagnostic()const{
    if(!diagnostic_){
        Map view;
        for(unsigned i=0;i<NativeRenderWords.size();++i)view.emplace_hint(view.end(),NativeRenderWords[i].id,words_[i]);
        diagnostic_.emplace(std::move(view));
    }
    return *diagnostic_;
}
std::uint32_t NativeRenderRegisters::at(std::uint32_t id)const{
    if(diagnostic_)return diagnostic_->at(id);
    if(id<RenderLookup.size() && RenderLookup[id].word)return words_[RenderLookup[id].word-1];
    return Map{}.at(id);
}
void NativeRenderRegisters::Set(std::uint32_t id,std::uint32_t value){
    const auto index=Lookup(id).word-1;
    auto& word=diagnostic_?diagnostic_->at(id):words_[index];
    if(word==value)return;
    word=value;
    const auto bit=DrawRuleBits[index];
    if(bit){
        if(DrawWordAllowed(DrawRules[index],value))rejected_draw_words_&=~bit;
        else rejected_draw_words_|=bit;
    }
    if((id>=52 && id<=59) || (id>=185 && id<=189))prepared_stencil_.reset();
    if(id==28 || (id>=34 && id<=38))prepared_fog_.reset();
}
void NativeRenderState::Render(std::uint32_t id,std::uint32_t value,bool retain_prepared_combiner){
    const auto& word=Word(id);LogicalValue(word,value);
    if(id==60)combiner.Factor(value,retain_prepared_combiner);
    else if(RenderLookup[id].vertex && vertex.Render(id,value)){}
    else if(id==22){if(value<1 || value>3)throw Unsupported("native cull mode");cull=value;}
    else if(id==9){if(value!=1 && value!=2)throw Unsupported("native shading mode outside FLAT/GOURAUD");shade=value;}
    else if(RenderLookup[id].raster)raster.Apply(static_cast<RasterRegister>(id),value);
    // Inactive parameters remain real logical state. ValidateDraw/ValidateClear
    // reject any requested operation whose GPU semantics are not implemented.
    registers.Set(id,value);
}
std::uint32_t NativeRenderState::Render(std::uint32_t id)const{
    const auto& lookup=Lookup(id);
    if(id==22)return cull;if(id==9)return shade;
    if(id==60)return materials::PackQuantizedArgb(combiner.State().factor);
    if(lookup.vertex)return vertex.Render(id);
    // Return the requested word without materializing all eleven raster words.
    switch(static_cast<RasterRegister>(id)){
    case RasterRegister::DepthTest:return raster.depth_test;
    case RasterRegister::DepthWrite:return raster.depth_write;
    case RasterRegister::AlphaTest:return raster.alpha_test;
    case RasterRegister::SourceBlend:return static_cast<std::uint32_t>(raster.source);
    case RasterRegister::DestinationBlend:return static_cast<std::uint32_t>(raster.destination);
    case RasterRegister::DepthCompare:return static_cast<std::uint32_t>(raster.depth_compare);
    case RasterRegister::AlphaReference:return raster.alpha_reference;
    case RasterRegister::AlphaCompare:return static_cast<std::uint32_t>(raster.alpha_compare);
    case RasterRegister::BlendEnable:return raster.blend_enable;
    case RasterRegister::ColorWrite:return raster.color_write;
    case RasterRegister::BlendOperation:return static_cast<std::uint32_t>(raster.operation);
    default:break;
    }
    return registers.at(id);
}
void NativeRenderState::Sampler(std::uint32_t slot,std::uint32_t id,std::uint32_t value){
    auto& state=samplers.at(slot);
    if(id<SamplerLookup.size() && SamplerLookup[id].extra){
        if(id==11 && value>1)throw std::invalid_argument("native sRGB sampler BOOL");
        auto& extra=sampler_extra_[slot];
        const auto field=SamplerLookup[id].extra-1;
        extra[field]=value;
        if(field){
            const auto bit=1u<<slot;
            if(extra[1] || extra[2] || extra[3] || extra[4])unsupported_sampler_slots_|=bit;
            else unsupported_sampler_slots_&=~bit;
        }
        return;
    }
    state.Apply(static_cast<SamplerRegister>(id),value);
}
std::uint32_t NativeRenderState::Sampler(std::uint32_t slot,std::uint32_t id)const{
    const auto& state=samplers.at(slot);
    // Read the serialized word directly; do not materialize all eight Words.
    switch(static_cast<SamplerRegister>(id)){
    case SamplerRegister::AddressU:return static_cast<std::uint32_t>(state.u);
    case SamplerRegister::AddressV:return static_cast<std::uint32_t>(state.v);
    case SamplerRegister::AddressW:return static_cast<std::uint32_t>(state.w);
    case SamplerRegister::MagFilter:return static_cast<std::uint32_t>(state.mag);
    case SamplerRegister::MinFilter:return static_cast<std::uint32_t>(state.min);
    case SamplerRegister::MipFilter:return static_cast<std::uint32_t>(state.mip);
    case SamplerRegister::LodBias:return std::bit_cast<std::uint32_t>(state.lod_bias);
    case SamplerRegister::MaxAnisotropy:return state.max_anisotropy;
    default:break;
    }
    if(id<SamplerLookup.size() && SamplerLookup[id].extra)
        return sampler_extra_[slot][SamplerLookup[id].extra-1];
    throw std::out_of_range("unknown native sampler register");
}
void NativeRenderState::ValidateClear()const{
    if(registers.at(174))throw Unsupported("native SCISSORTESTENABLE requires scissor provider");
}
materials::PixelFogUniforms NativeRenderState::PixelFog()const{
    return materials::PreparePixelFog(Render(28)!=0,Render(35),std::bit_cast<float>(Render(36)),std::bit_cast<float>(Render(37)),std::bit_cast<float>(Render(38)),Render(34),vertex.Transform(3));
}
void NativeRenderState::ValidateDraw(bool points,bool lines,std::uint32_t samples,std::uint32_t quality)const{
    (void)PrepareDraw(points,lines,samples,quality);
}
PreparedDrawState NativeRenderState::PrepareDraw(bool points,bool lines,std::uint32_t samples,std::uint32_t quality,
                                                 bool optimize,bool cached_draw_rules,bool cached_sampler_rules,bool prepare_fill_mode,
                                                 bool cache_fog)const{
    // D3D9's enable and write-mask registers have no raster effect on a
    // single-sample target, but remain observable/restorable logical state.
    // A true multisample attachment still needs a separate pipeline/resolve.
    if(samples || quality)throw Unsupported("native multisample target/resolve pipeline unavailable");
    const auto raster_words=raster.Words();
    auto raw=[&](std::uint32_t id){return registers.at(id);};
    auto read=[&](std::uint32_t id){
        const auto& kind=RenderLookup[id];
        // The local caller already resolved this known ID above.
        if(kind.vertex)return vertex.Render(id);
        if(id==9)return shade;if(id==22)return cull;
        if(id==60)return materials::PackQuantizedArgb(combiner.State().factor);
        if(kind.raster)return raster_words[kind.raster-1];
        return raw(id);
    };
    // Keep the original preflight order, including true std::map::at errors.
    if(raw(174))throw Unsupported("native SCISSORTESTENABLE requires scissor provider");
    PreparedDrawState draw;
    const bool canonical=optimize && registers.Canonical();
    const bool fog_enabled=read(28)!=0;
    if(!canonical || fog_enabled){
        const auto& projection=vertex.Projection();
        const auto prepare_fog=[&]{
            return materials::PreparePixelFog(fog_enabled,read(35),std::bit_cast<float>(read(36)),
                std::bit_cast<float>(read(37)),std::bit_cast<float>(read(38)),read(34),projection);
        };
        if(canonical && cache_fog){
            // Fog only distinguishes the affine and perspective forms using
            // these four projection elements; other matrix entries are irrelevant.
            const std::array<float,4> shape{projection[3],projection[7],projection[11],projection[15]};
            auto& cache=registers.prepared_fog_;
            if(!cache || cache->projection!=shape)cache=NativeRenderRegisters::PreparedFog{shape,prepare_fog()};
            draw.fog=cache->values;
        }else draw.fog=prepare_fog();
    }
    if(canonical && registers.prepared_stencil_)draw.stencil=*registers.prepared_stencil_;
    else{
        draw.stencil=ReadStencilState(read);
        if(canonical)registers.prepared_stencil_=draw.stencil;
    }
    auto require=[&](std::string_view name,bool ok){if(!ok)throw Unsupported("native draw requires "+std::string(name));};
    auto validate_word=[&](unsigned i){
        const auto& word=NativeRenderWords[i];
        const auto value=read(word.id);
        const auto rule=DrawRules[i];
        if(rule==DrawRule::SeparateAlpha && !raster.blend_enable)return;
        require(word.name,DrawWordAllowed(rule,value));
    };
    if(canonical && cached_draw_rules){
        const auto rejected=raster.blend_enable?registers.rejected_draw_words_:
            registers.rejected_draw_words_&~SeparateAlphaBit;
        if(rejected)require(NativeRenderWords[ActiveDrawRules[std::countr_zero(rejected)]].name,false);
    }else if(canonical){
        // All inactive words are present by construction. Preserve the
        // original rule order while only reading words that can reject a draw.
        for(auto i:ActiveDrawRules)validate_word(i);
    }else{
        for(unsigned i=0;i<NativeRenderWords.size();++i)validate_word(i);
    }
    require("point rasterization",!points);
    if(prepare_fill_mode && canonical)draw.fill_mode=raw(8);
    if(lines || (draw.fill_mode?draw.fill_mode:Render(8))==2){
        // Original minimap/selection use solid one-pixel aliased lines with
        // LASTPIXEL=TRUE. The SDK has no independent last-pixel toggle; do not
        // claim the unrepresented FALSE or antialiased modes are supported.
        require("LASTPIXEL=TRUE native lines",Render(16)==1);
        require("aliased native lines",Render(176)==0);
    }
    draw.combiner=combiner.Prepare(optimize);
    auto candidates=cached_sampler_rules?unsupported_sampler_slots_:255u;
    for(;candidates;candidates&=candidates-1){
        const auto slot=std::countr_zero(candidates);
        if(!(draw.combiner.stages[slot].alpha[3]&1u))continue;
        for(unsigned i=1;i<ExtraSamplerRegisters.size();++i)
            if(sampler_extra_[slot][i])throw Unsupported("native sampled texture requires "+std::string(NativeSamplerWords[ExtraSamplerRegisters[i]-1].name));
    }
    return draw;
}
MeshStencilState NativeRenderState::Stencil()const{return ReadStencilState([&](unsigned id){return Render(id);});}
struct NativeStateStore::Control {
    std::shared_ptr<NativeRenderState> state=std::make_shared<NativeRenderState>();
    std::size_t leases{};
    bool alive{true},frame{};
};
struct NativeStateStore::Lease final:DeviceStateLease {
    std::shared_ptr<Control> owner;
    std::shared_ptr<NativeRenderState> saved;
    buffers::BindingSnapshot bindings;
    explicit Lease(std::shared_ptr<Control> c,buffers::BindingSnapshot b)
        :owner(std::move(c)),saved(owner->state),bindings(std::move(b)){
        if(owner->leases==std::numeric_limits<std::size_t>::max())throw std::overflow_error("native state lease count");
        ++owner->leases;
    }
    ~Lease(){--owner->leases;}
    DeviceResult Restore()noexcept override {
        if(!owner->alive)return DeviceLost;
        if(owner->frame || !bindings.CanRestore())return InvalidCall;
        // No heap allocation, uploads, setters, or partial per-register Apply.
        // Deko Record emits this complete authoritative state on the next draw.
        if(!bindings.Restore())return InvalidCall;
        owner->state=saved;return DeviceSuccess;
    }
};
NativeStateStore::NativeStateStore():control_(std::make_shared<Control>()){}
NativeStateStore::~NativeStateStore(){Close();}
const NativeRenderState& NativeStateStore::Read()const {if(!control_->alive)throw Unsupported("native state device lifetime ended");return *control_->state;}
NativeRenderState& NativeStateStore::Edit(){
    if(!control_->alive)throw Unsupported("native state device lifetime ended");
    // Snapshots are immutable. All device setters enter through this COW gate.
    if(control_->state.use_count()!=1)control_->state=std::make_shared<NativeRenderState>(*control_->state);
    return *control_->state;
}
std::unique_ptr<DeviceStateLease> NativeStateStore::Capture(){
    if(!control_->alive)throw Unsupported("native state device lifetime ended");
    if(control_->frame)throw Unsupported("native state capture requires a quiescent frame");
    auto* context=buffers::BoundContext();
    auto bindings=context?context->CaptureBindings():buffers::BindingSnapshot{};
    return std::make_unique<Lease>(control_,std::move(bindings));
}
std::size_t NativeStateStore::Outstanding()const noexcept{return control_->leases;}
void NativeStateStore::AddDeviceTextureReferences(native_texture::DeviceReferences& references)const noexcept{
    if(!control_->alive || !control_->state){references.Deny();return;}
    // A snapshot sharing this same state is an external logical owner even
    // though its texture fields have not yet been copied by the COW gate.
    if(control_->state.use_count()==1)for(const auto& field:control_->state->textures)references.Add(field);
}
void NativeStateStore::ResetPrepared(std::shared_ptr<NativeRenderState> value,bool clear_bindings)noexcept{
    if(!control_->alive || control_->frame || !value)std::terminate();
    control_->state=std::move(value);
    if(clear_bindings)if(auto* context=buffers::BoundContext())context->ClearBindings();
}
void NativeStateStore::Frame(bool value)noexcept{control_->frame=value;}
void NativeStateStore::Close()noexcept{control_->alive=false;control_->state.reset();}
}
