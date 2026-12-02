// SPDX-License-Identifier: GPL-2.0-or-later
// Executes the production upload code with synchronous deko3d API fixtures.
#include "texture_store.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>

namespace nt = srhd_awa::matrixgame::native_texture;
namespace lt = srhd_awa::matrixgame::legacy_texture;

namespace {
constexpr unsigned ImageBytes = 256;
struct Memory { std::vector<std::byte> bytes; };
Memory& Block(DkMemBlock handle) { return *reinterpret_cast<Memory*>(handle); }

unsigned live_blocks, allocations, images, descriptors, submissions, waits;
enum class Failure { None, Record, Submit, Wait };
Failure failure;
enum class Transfer { Empty, Ready, Copied, Visible, Submitted, Flushed, Waited };
Transfer transfer;
bool queue_lost;
const DkImage* destination;
std::span<const std::byte> submitted_pixels;
std::byte expected_pixel;

void ResetFixture() {
    assert(live_blocks == 0);
    allocations = images = descriptors = submissions = waits = 0;
    failure = Failure::None;
    transfer = Transfer::Empty;
    queue_lost = false;
    destination = nullptr;
    submitted_pixels = {};
    expected_pixel = {};
}

void CheckPixels() {
    assert(!submitted_pixels.empty());
    assert(std::all_of(submitted_pixels.begin(), submitted_pixels.end(),
        [](std::byte value) { return value == expected_pixel; }));
}

struct Canvas {
    IDirect3DTexture9* token{};
    explicit Canvas(nt::DekoTextureStore& store, unsigned width = 8, unsigned height = 4) {
        auto session = std::make_shared<nt::Session>();
        session->upload = [&store](const nt::Texture& t) { return store.Upload(t); };
        assert(nt::CreateCanvas(std::move(session), width, height, &token) == 0);
    }
    ~Canvas() { nt::Release(token); }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    void Frame(std::byte value) {
        const auto texture = nt::Find(token);
        lt::LockedRect lock{};
        assert(nt::Lock(token, 0, &lock, nullptr, 0) == 0);
        std::fill_n(static_cast<std::byte*>(lock.pBits),
                    texture->levels.front().bytes.size(), value);
        assert(nt::Unlock(token, 0) == 0);
        expected_pixel = value;
        nt::Preload(token);
    }
};

void StreamPaddedRows() {
    ResetFixture();
    nt::DekoTextureStore store(nullptr, nullptr, DK_MEMBLOCK_ALIGNMENT);
    auto session = std::make_shared<nt::Session>();
    session->upload = [&store](const nt::Texture& t) { return store.Upload(t); };
    session->upload_canvas = [&store](const nt::Texture& t,std::span<const std::byte> rows,int pitch) {
        return store.Upload(t,rows,pitch);
    };
    IDirect3DTexture9* token{};
    assert(nt::CreateStreamedCanvas(session,8,4,&token)==0);
    const auto texture=nt::Find(token);
    assert(texture->levels.front().bytes.empty());
    std::array<std::byte,76> source;
    for (unsigned row=0; row<4; ++row)
        std::fill_n(source.begin()+row*20,16,std::byte{43});
    for (unsigned row=0; row<3; ++row)
        std::fill_n(source.begin()+row*20+16,4,std::byte{249});
    expected_pixel=std::byte{43};
    bool rejected=false;
    try { nt::RefreshCanvas(token,std::span(source).first(75),20); }
    catch(const std::invalid_argument&) { rejected=true; }
    assert(rejected && submissions==0);
    nt::RefreshCanvas(token,source,20);
    auto pinned=nt::Resident(texture);
    assert(submissions==1 && waits==1 && pinned==texture->image);
    nt::RefreshCanvas(token,source,20);
    assert(submissions==2 && waits==2 && pinned!=texture->image);
    session->Invalidate();
    rejected=false;
    try { (void)nt::Resident(texture); }
    catch(const std::exception&) { rejected=true; }
    assert(rejected && submissions==2);
    nt::RefreshCanvas(token,source,20);
    assert(submissions==3 && waits==3 && nt::Resident(texture)==texture->image);
    nt::Release(token);
}

void ReuseAndTrim() {
    ResetFixture();
    nt::DekoTextureStore store(nullptr, nullptr, DK_MEMBLOCK_ALIGNMENT);
    Canvas canvas(store);
    assert(allocations == 2 && submissions == 0);
    canvas.Frame(std::byte{1});
    const auto* first = destination;
    for (unsigned n = 2; n <= 120; ++n) {
        canvas.Frame(std::byte(n));
        assert(destination == first);
    }
    assert(submissions == 120 && waits == 120 && images == 1 && descriptors == 1);
    assert(allocations == 3 && live_blocks == 3);

    auto pinned = nt::Find(canvas.token)->image;
    canvas.Frame(std::byte{121});
    assert(destination != first && images == 2 && allocations == 3);
    pinned.reset();
    assert(store.Free() == store.Capacity() - ImageBytes);

    auto target = store.AllocateTarget(64, 64, 21);
    assert(live_blocks == 2);
    canvas.Frame(std::byte{122});
    assert(allocations == 4 && live_blocks == 3);

    Canvas larger(store, 1024, 8);
    larger.Frame(std::byte{123});
    assert(allocations == 5 && live_blocks == 3);
    larger.Frame(std::byte{124});
    assert(allocations == 5);

    auto other_session = std::make_shared<nt::Session>();
    other_session->upload = [&store](const nt::Texture& t) { return store.Upload(t); };
    IDirect3DTexture9* other{};
    expected_pixel = {};
    assert(nt::Create(other_session, 8, 4, 1, 0, 23, 1, &other) == 0);
    assert(allocations == 6 && live_blocks == 2);
    nt::Release(other);
    larger.Frame(std::byte{125});
    assert(allocations == 7 && live_blocks == 3);

    Canvas oversized(store, 2048, 1025);
    oversized.Frame(std::byte{126});
    oversized.Frame(std::byte{127});
    assert(allocations == 9 && live_blocks == 2);
    std::puts("CANVAS_STAGING 120_FRAMES 1_BLOCK GROWTH TRIM LIMIT PIXELS PASS");
}

void LostBeforeSubmit() {
    ResetFixture();
    nt::DekoTextureStore store(nullptr, nullptr, DK_MEMBLOCK_ALIGNMENT);
    Canvas canvas(store);
    canvas.Frame(std::byte{1});
    failure = Failure::Record;
    bool failed = false;
    try { canvas.Frame(std::byte{2}); }
    catch (const std::runtime_error&) { failed = true; }
    assert(failed && queue_lost && !store.HasFailedTransfer());
    assert(allocations == 3 && submissions == 1 && live_blocks == 2);
}

void PreserveFailedTransfer(Failure stage) {
    ResetFixture();
    nt::DekoTextureStore store(nullptr, nullptr, DK_MEMBLOCK_ALIGNMENT);
    const auto capacity = store.Capacity();
    {
        Canvas canvas(store);
        canvas.Frame(std::byte{1});
        auto owner = nt::Find(canvas.token);
        auto pinned = owner->image;
        failure = stage;
        bool failed = false;
        try { canvas.Frame(std::byte{2}); }
        catch (const std::runtime_error&) { failed = true; }
        assert(failed && queue_lost && store.HasFailedTransfer());
        assert(owner->dirty && owner->image == pinned);
        assert(submissions == 2 && waits == (stage == Failure::Wait ? 2u : 1u));
        assert(allocations == 3 && live_blocks == 3 && store.Free() == capacity - 2*ImageBytes);
    }
    assert(live_blocks == 3 && store.Free() == capacity - ImageBytes);
    CheckPixels();
}
}

DkMemBlock dkMemBlockCreate(const DkMemBlockMaker* maker) {
    auto memory = std::make_unique<Memory>();
    memory->bytes.resize(maker->size);
    ++allocations;
    ++live_blocks;
    return reinterpret_cast<DkMemBlock>(memory.release());
}
void dkMemBlockDestroy(DkMemBlock handle) { --live_blocks; delete &Block(handle); }
void* dkMemBlockGetCpuAddr(DkMemBlock handle) { return Block(handle).bytes.data(); }
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock handle) { return reinterpret_cast<DkGpuAddr>(Block(handle).bytes.data()); }
std::uint32_t dkMemBlockGetSize(DkMemBlock handle) { return static_cast<std::uint32_t>(Block(handle).bytes.size()); }

DkCmdBuf dkCmdBufCreate(const DkCmdBufMaker*) { return reinterpret_cast<DkCmdBuf>(&submissions); }
void dkCmdBufDestroy(DkCmdBuf) {}
void dkCmdBufAddMemory(DkCmdBuf, DkMemBlock, std::uint32_t, std::uint32_t) {}
DkCmdList dkCmdBufFinishList(DkCmdBuf) {
    assert(transfer == Transfer::Visible);
    if (failure == Failure::Record) queue_lost = true;
    return 1;
}
void dkCmdBufClear(DkCmdBuf) {
    submitted_pixels = {};
    transfer = Transfer::Empty;
}
void dkCmdBufBarrier(DkCmdBuf, DkBarrier barrier, std::uint32_t flags) {
    if (transfer == Transfer::Empty) {
        assert(barrier == DkBarrier_None && flags == DkInvalidateFlags_L2Cache);
        transfer = Transfer::Ready;
    } else {
        assert(transfer == Transfer::Copied && barrier == DkBarrier_Full);
        assert(flags == (DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache));
        transfer = Transfer::Visible;
    }
}
void dkCmdBufCopyBufferToImage(DkCmdBuf, const DkCopyBuf* source,
                              const DkImageView* view, const DkImageRect* rect, std::uint32_t) {
    assert(transfer == Transfer::Ready);
    transfer = Transfer::Copied;
    destination = view->pImage;
    submitted_pixels = {reinterpret_cast<const std::byte*>(source->addr),
                        std::size_t(rect->width)*rect->height*2};
}

bool dkQueueIsInErrorState(DkQueue) { return queue_lost; }
void dkQueueSubmitCommands(DkQueue, DkCmdList) {
    assert(transfer == Transfer::Visible);
    transfer = Transfer::Submitted;
    ++submissions;
    CheckPixels();
    queue_lost = failure == Failure::Submit;
}
void dkQueueFlush(DkQueue) {
    assert(!queue_lost && transfer == Transfer::Submitted);
    transfer = Transfer::Flushed;
}
void dkQueueWaitIdle(DkQueue) {
    assert(transfer == Transfer::Flushed);
    transfer = Transfer::Waited;
    ++waits;
    CheckPixels();
    queue_lost = failure == Failure::Wait;
}

void dkImageLayoutInitialize(DkImageLayout*, const DkImageLayoutMaker*) {}
std::uint64_t dkImageLayoutGetSize(const DkImageLayout*) { return ImageBytes; }
std::uint32_t dkImageLayoutGetAlignment(const DkImageLayout*) { return ImageBytes; }
void dkImageInitialize(DkImage*, const DkImageLayout*, DkMemBlock, std::uint32_t) { ++images; }
void dkImageDescriptorInitialize(DkImageDescriptor*, const DkImageView*, bool, bool) { ++descriptors; }

int main() {
    ReuseAndTrim();
    StreamPaddedRows();
    LostBeforeSubmit();
    PreserveFailedTransfer(Failure::Submit);
    PreserveFailedTransfer(Failure::Wait);
    assert(live_blocks == 0);
    std::puts("CANVAS_STAGING FAILURE_AFTER_SUBMIT_AND_WAIT OWNERS_RETAINED PASS");
}
