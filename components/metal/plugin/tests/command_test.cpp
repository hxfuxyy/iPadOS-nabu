#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>

#include "hakios-metal/command.hpp"
#include "hakios-metal/fake_gpu.hpp"
#include "test.hpp"

using namespace hakios::metal;

namespace {
struct Rig {
    explicit Rig(bool async = false, uint32_t delayUs = 0, bool recovers = true) {
        auto f = std::make_unique<FakeGpu>(async, delayUs, recovers);
        fake = f.get();
        gpu = std::make_unique<Gpu>(std::move(f));
        std::string why;
        queue = CommandQueue::make(*gpu, &why);
    }
    ~Rig() {
        queue.reset();
    }
    FakeGpu* fake;
    std::unique_ptr<Gpu> gpu;
    std::shared_ptr<CommandQueue> queue;
};

std::shared_ptr<Buffer> buffer(Rig& r, uint64_t n) {
    std::string why;
    auto b = newBuffer(*r.gpu, n, &why);
    CHECK(b != nullptr);
    return b;
}
}

TEST(gpu_params) {
    Rig r;
    uint64_t v = 0;
    CHECK_EQ(r.gpu->param(kParamGpuId, &v), 0);
    CHECK_EQ(v, 0ull);
    CHECK_EQ(r.gpu->param(kParamChipId, &v), 0);
    CHECK_EQ(uint32_t(v), 0x06030500u);
    CHECK_EQ(v >> 32, FakeGpu::kSpeedBin);
    CHECK_EQ(r.gpu->chipId(), 0x06030500u);
    CHECK_EQ(r.gpu->param(kParamGmemSize, &v), 0);
    CHECK_EQ(v, 512ull * 1024);
    CHECK_EQ(r.gpu->param(kParamMaxFreq, &v), 0);
    CHECK_EQ(v, 550000000ull);
    CHECK_EQ(r.gpu->param(kParamFaults, &v), 0);
    CHECK_EQ(v, 0ull);
    CHECK_EQ(r.gpu->param(kParamPriorities, &v), 0);
    CHECK_EQ(v, 1ull);
    CHECK_EQ(r.gpu->param(kParamHighestBankBit, &v), 0);
    CHECK_EQ(v, 14ull);
    CHECK_EQ(r.gpu->param(kParamUbwcSwizzle, &v), 0);
    CHECK_EQ(v, 6ull);
    CHECK_EQ(r.gpu->param(kParamMacrotileMode, &v), 0);
    CHECK_EQ(v, 1ull);
    CHECK_EQ(r.gpu->param(0x0e, &v), EINVAL);
    CHECK_EQ(r.gpu->param(0x0f, &v), EINVAL);
    CHECK_EQ(r.gpu->param(0x99, &v), EINVAL);
}

TEST(copy_moves_the_bytes) {
    Rig r;
    auto a = buffer(r, 1 << 20), b = buffer(r, 1 << 20);
    std::mt19937 rng(7);
    auto* pa = static_cast<uint32_t*>(a->contents());
    for (size_t i = 0; i < (1 << 18); i++) pa[i] = rng();
    memset(b->contents(), 0, 1 << 20);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->copy(*a, 4096, *b, 8192, 500000));
    cb->commit();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kCompleted);
    CHECK(memcmp(static_cast<uint8_t*>(b->contents()) + 8192, static_cast<uint8_t*>(a->contents()) + 4096, 500000) == 0);
    auto* pb = static_cast<uint8_t*>(b->contents());
    bool clean = true;
    for (size_t i = 0; i < 8192; i++) clean = clean && pb[i] == 0;
    for (size_t i = 8192 + 500000; i < (1 << 20); i++) clean = clean && pb[i] == 0;
    CHECK(clean);
    CHECK_EQ(r.fake->stats().faults, 0u);
}

TEST(fill_any_length) {
    Rig r;
    auto b = buffer(r, 1 << 20);
    for (uint64_t len : {4ull, 64ull, 256ull, 260ull, 4096ull, 65540ull, 999996ull}) {
        memset(b->contents(), 0x11, 1 << 20);
        auto cb = r.queue->commandBuffer();
        CHECK(cb->fill(*b, 16, len, 0xa5));
        cb->commit();
        cb->waitUntilCompleted();
        auto* p = static_cast<uint8_t*>(b->contents());
        bool ok = p[15] == 0x11 && p[16 + len] == 0x11;
        for (uint64_t i = 16; i < 16 + len; i++) ok = ok && p[i] == 0xa5;
        CHECK(ok);
    }
    CHECK_EQ(r.fake->stats().faults, 0u);
}

TEST(copy_then_fill_in_one_buffer_keeps_order) {
    Rig r;
    auto a = buffer(r, 4096), b = buffer(r, 4096);
    memset(a->contents(), 0x5a, 4096);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->fill(*b, 0, 4096, 0x00));
    CHECK(cb->copy(*a, 0, *b, 1024, 1024));
    CHECK(cb->fill(*b, 1536, 256, 0xff));
    cb->commit();
    cb->waitUntilCompleted();
    auto* p = static_cast<uint8_t*>(b->contents());
    CHECK_EQ(p[1023], 0x00);
    CHECK_EQ(p[1024], 0x5a);
    CHECK_EQ(p[1535], 0x5a);
    CHECK_EQ(p[1536], 0xff);
    CHECK_EQ(p[1791], 0xff);
    CHECK_EQ(p[1792], 0x5a);
    CHECK_EQ(p[2048], 0x00);
}

TEST(unaligned_copies_go_through_the_2d_engine_byte_for_byte) {
    Rig r;
    auto a = buffer(r, 65536), b = buffer(r, 65536);
    auto* pa = static_cast<uint8_t*>(a->contents());
    auto* pb = static_cast<uint8_t*>(b->contents());
    for (uint32_t i = 0; i < 65536; i++) pa[i] = uint8_t(i % 251 + 1);
    memset(pb, 0xee, 65536);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->copy(*a, 1, *b, 70, 37));
    CHECK(cb->copy(*a, 3, *b, 1029, 20000));
    cb->commit();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kCompleted);
    CHECK_EQ(r.fake->stats().faults, 0u);
    CHECK(memcmp(pb + 70, pa + 1, 37) == 0);
    CHECK(memcmp(pb + 1029, pa + 3, 20000) == 0);
    CHECK_EQ(pb[69], 0xee);
    CHECK_EQ(pb[107], 0xee);
    CHECK_EQ(pb[1028], 0xee);
    CHECK_EQ(pb[21029], 0xee);
}

TEST(copies_outside_a_buffer_and_unaligned_fills_are_refused) {
    Rig r;
    auto a = buffer(r, 4096), b = buffer(r, 4096);
    auto cb = r.queue->commandBuffer();
    CHECK(!cb->copy(*a, 0, *b, 4000, 200));
    std::atomic<int> handled{0};
    cb->addCompletedHandler([&](CommandBuffer& c) { handled += c.status() == CommandBuffer::kError ? 1 : 100; });
    cb->commit();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kError);
    CHECK(!cb->error().empty());
    CHECK_EQ(handled.load(), 1);
    CHECK_EQ(r.fake->stats().submits, 0u);
    auto cb2 = r.queue->commandBuffer();
    CHECK(!cb2->fill(*b, 2, 4, 0));
}

TEST(handlers_run_in_commit_order_while_the_gpu_is_behind) {
    Rig r(true, 200);
    auto b = buffer(r, 65536);
    std::vector<int> order;
    std::mutex m;
    std::vector<std::shared_ptr<CommandBuffer>> all;
    r.fake->pause();
    for (int i = 0; i < 40; i++) {
        auto cb = r.queue->commandBuffer();
        cb->fill(*b, 4 * i, 4, uint8_t(i));
        cb->addCompletedHandler([&, i](CommandBuffer&) {
            std::lock_guard<std::mutex> g(m);
            order.push_back(i);
        });
        cb->commit();
        CHECK(cb->status() == CommandBuffer::kScheduled);
        all.push_back(cb);
    }
    r.fake->resume();
    all.back()->waitUntilCompleted();
    for (auto& cb : all) cb->waitUntilCompleted();
    CHECK_EQ(order.size(), size_t(40));
    bool inOrder = true;
    for (int i = 0; i < int(order.size()); i++) inOrder = inOrder && order[i] == i;
    CHECK(inOrder);
    auto* p = static_cast<uint8_t*>(b->contents());
    CHECK_EQ(p[4 * 39], 39);
}

TEST(command_memory_is_used_again) {
    Rig r(true);
    auto b = buffer(r, 4096);
    for (int i = 0; i < 100; i++) {
        auto cb = r.queue->commandBuffer();
        cb->fill(*b, 0, 4096, uint8_t(i));
        cb->commit();
        cb->waitUntilCompleted();
    }
    CHECK(r.queue->idleCommandBuffers() <= 2);
    CHECK(r.fake->liveBuffers() <= 4);
}

TEST(buffers_are_given_back) {
    Rig r;
    {
        auto a = buffer(r, 1 << 16);
        auto b = buffer(r, 1 << 16);
        CHECK(r.fake->liveBuffers() >= 2);
    }
    CHECK_EQ(r.fake->liveBuffers(), 0u);
}

TEST(a_bad_stream_is_a_hang_the_kernel_resets_the_gpu_for) {
    Rig r;
    int e = 0;
    auto bo = r.gpu->newBo(4096, 0, &e);
    auto* w = static_cast<uint32_t*>(bo->cpu());
    w[0] = pm4::type7(0x7f, 0) ^ (1u << 15);
    uint32_t fence = 0;
    CHECK_EQ(r.gpu->submit(0, *bo, 0, 1, {}, &fence), 0);
    CHECK_EQ(r.gpu->wait(0, fence, 1000000000), ETIMEDOUT);
    CHECK_EQ(r.fake->stats().faults, 1u);
    CHECK_EQ(r.gpu->faults(), 1ull);
    w[0] = pm4::type7(pm4::kNop, 0);
    CHECK_EQ(r.gpu->submit(0, *bo, 0, 1, {}, &fence), 0);
    CHECK_EQ(r.gpu->wait(0, fence, 1000000000), 0);
    CHECK_EQ(r.gpu->faults(), 1ull);
}

TEST(a_command_buffer_behind_a_hang_is_given_up_not_run) {
    Rig r(true);
    auto b = buffer(r, 4096);
    memset(b->contents(), 0, 4096);
    r.fake->pause();
    int e = 0;
    auto bad = r.gpu->newBo(4096, 0, &e);
    static_cast<uint32_t*>(bad->cpu())[0] = pm4::type7(0x7f, 0) ^ (1u << 15);
    uint32_t fence = 0;
    CHECK_EQ(r.gpu->submit(0, *bad, 0, 1, {}, &fence), 0);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->fill(*b, 0, 4096, 0xee));
    cb->commit();
    r.fake->resume();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kError);
    CHECK(cb->error().find("given up") != std::string::npos);
    CHECK_EQ(static_cast<uint8_t*>(b->contents())[0], 0);
    CHECK_EQ(r.gpu->faults(), 1ull);
    auto cb2 = r.queue->commandBuffer();
    CHECK(cb2->fill(*b, 0, 4096, 0xee));
    cb2->commit();
    cb2->waitUntilCompleted();
    CHECK(cb2->status() == CommandBuffer::kCompleted);
    CHECK_EQ(static_cast<uint8_t*>(b->contents())[4095], 0xee);
}

TEST(without_recovery_the_first_hang_ends_every_later_wait) {
    Rig r(false, 0, false);
    int e = 0;
    auto bo = r.gpu->newBo(4096, 0, &e);
    auto* w = static_cast<uint32_t*>(bo->cpu());
    w[0] = pm4::type7(0x7f, 0) ^ (1u << 15);
    uint32_t fence = 0;
    CHECK_EQ(r.gpu->submit(0, *bo, 0, 1, {}, &fence), 0);
    CHECK_EQ(r.gpu->wait(0, fence, 1000000000), ETIMEDOUT);
    CHECK_EQ(r.gpu->faults(), 0ull);
    w[0] = pm4::type7(pm4::kNop, 0);
    CHECK_EQ(r.gpu->submit(0, *bo, 0, 1, {}, &fence), 0);
    CHECK_EQ(r.gpu->wait(0, fence, 1000000000), ETIMEDOUT);
    auto b = buffer(r, 4096);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->fill(*b, 0, 4096, 0x11));
    cb->commit();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kError);
    CHECK(cb->error().find("without gpu_recover=1") != std::string::npos);
}

TEST(a_fence_never_handed_out_is_a_hang) {
    Rig r;
    CHECK_EQ(r.gpu->wait(0, 7, 1000000), ETIMEDOUT);
    CHECK_EQ(r.gpu->faults(), 1ull);
}

TEST(big_copies_are_cut_into_packets_the_gpu_takes) {
    Rig r;
    auto a = buffer(r, 16 << 20), b = buffer(r, 16 << 20);
    auto* pa = static_cast<uint32_t*>(a->contents());
    for (size_t i = 0; i < (4u << 20); i++) pa[i] = uint32_t(i * 2654435761u);
    auto cb = r.queue->commandBuffer();
    CHECK(cb->copy(*a, 0, *b, 0, 16 << 20));
    CHECK(cb->fill(*a, 0, 16 << 20, 0x77));
    cb->commit();
    cb->waitUntilCompleted();
    CHECK(cb->status() == CommandBuffer::kCompleted);
    CHECK_EQ(static_cast<uint32_t*>(b->contents())[(4u << 20) - 1], uint32_t(((4u << 20) - 1) * 2654435761u));
    CHECK_EQ(static_cast<uint8_t*>(a->contents())[(16 << 20) - 1], 0x77);
    CHECK_EQ(r.fake->stats().faults, 0u);
}

namespace {
struct Recording : Transport {
    explicit Recording(std::unique_ptr<FakeGpu> f) : fake(std::move(f)) {}
    int call(uint32_t request, void* data, size_t size) override {
        if (request == kGemSubmit) {
            const auto* s = static_cast<const MsmGemSubmit*>(data);
            const auto* b = reinterpret_cast<const MsmSubmitBo*>(uintptr_t(s->bos));
            bos.assign(b, b + s->nr_bos);
        }
        return fake->call(request, data, size);
    }
    void* map(uint32_t handle, uint64_t size) override { return fake->map(handle, size); }
    void unmap(uint32_t handle, void* address) override { fake->unmap(handle, address); }
    int64_t nowNs() override { return fake->nowNs(); }
    std::unique_ptr<FakeGpu> fake;
    std::vector<MsmSubmitBo> bos;
};
}

TEST(a_submission_names_each_buffer_once_with_every_use_it_had) {
    auto t = std::make_unique<Recording>(std::make_unique<FakeGpu>());
    Recording* rec = t.get();
    Gpu gpu(std::move(t));
    int e = 0;
    auto commands = gpu.newBo(4096, 0, &e);
    auto a = gpu.newBo(4096, 0, &e), b = gpu.newBo(4096, 0, &e), c = gpu.newBo(4096, 0, &e);
    CHECK(commands && a && b && c);
    const uint32_t nop = pm4::type7(pm4::kNop, 0);
    memcpy(commands->cpu(), &nop, 4);
    std::vector<BoUse> uses;
    for (int i = 0; i < 50; i++) {
        uses.push_back(BoUse{a.get(), false});
        uses.push_back(BoUse{b.get(), i == 17});
        uses.push_back(BoUse{commands.get(), true});
    }
    uses.push_back(BoUse{c.get(), true});
    uint32_t fence = 0;
    CHECK_EQ(gpu.submit(0, *commands, 0, 1, uses, &fence), 0);
    CHECK_EQ(gpu.wait(0, fence, 1000000000), 0);
    CHECK_EQ(rec->bos.size(), 4u);
    if (rec->bos.size() != 4) return;
    CHECK_EQ(rec->bos[0].handle, commands->handle());
    CHECK_EQ(rec->bos[0].flags, uint32_t(kSubmitBoRead));
    CHECK_EQ(rec->bos[1].handle, a->handle());
    CHECK_EQ(rec->bos[1].flags, uint32_t(kSubmitBoRead));
    CHECK_EQ(rec->bos[2].handle, b->handle());
    CHECK_EQ(rec->bos[2].flags, uint32_t(kSubmitBoRead | kSubmitBoWrite));
    CHECK_EQ(rec->bos[3].handle, c->handle());
    CHECK_EQ(rec->bos[3].flags, uint32_t(kSubmitBoWrite));
}

TEST(recent_surface_buffers_stay_cached_across_eight_surfaces) {
    struct Counting : Transport {
        explicit Counting(std::unique_ptr<FakeGpu> f) : fake(std::move(f)) {}
        int call(uint32_t request, void* data, size_t size) override {
            if (request == kHakiosSurface) surfaceCalls++;
            return fake->call(request, data, size);
        }
        void* map(uint32_t handle, uint64_t size) override { return fake->map(handle, size); }
        void unmap(uint32_t handle, void* address) override { fake->unmap(handle, address); }
        int64_t nowNs() override { return fake->nowNs(); }
        std::unique_ptr<FakeGpu> fake;
        uint32_t surfaceCalls = 0;
    };
    auto fake = std::make_unique<FakeGpu>();
    for (uint32_t i = 0; i < 8; i++) {
        fake->addSurface(100 + i, 64, 16, 256, 0x42475241u);
    }
    auto t = std::make_unique<Counting>(std::move(fake));
    Counting* counting = t.get();
    Gpu gpu(std::move(t));
    SurfaceInfo info{};
    std::string why;
    for (uint32_t pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < 8; i++) {
            auto buf = surfaceBuffer(gpu, 100 + i, &info, &why);
            CHECK(buf != nullptr);
        }
    }
    CHECK_EQ(counting->surfaceCalls, 8u);
}

TEST(submit_blocking_in_kernel_does_not_block_waiter_completion) {
    struct BlockingSubmit : Transport {
        explicit BlockingSubmit(std::unique_ptr<FakeGpu> f) : fake(std::move(f)) {}
        int call(uint32_t request, void* data, size_t size) override {
            if (request == kGemSubmit) {
                int n = submitCount.fetch_add(1) + 1;
                if (n == 2) {
                    std::unique_lock<std::mutex> g(m);
                    inSecondSubmit = true;
                    cv.notify_all();
                    cv.wait(g, [this] { return allowSecondSubmit; });
                }
            }
            return fake->call(request, data, size);
        }
        void* map(uint32_t handle, uint64_t size) override { return fake->map(handle, size); }
        void unmap(uint32_t handle, void* address) override { fake->unmap(handle, address); }
        int64_t nowNs() override { return fake->nowNs(); }
        std::unique_ptr<FakeGpu> fake;
        std::atomic<int> submitCount{0};
        std::mutex m;
        std::condition_variable cv;
        bool inSecondSubmit = false;
        bool allowSecondSubmit = false;
    };
    auto fake = std::make_unique<FakeGpu>(true);
    FakeGpu* fakePtr = fake.get();
    auto transport = std::make_unique<BlockingSubmit>(std::move(fake));
    BlockingSubmit* blocking = transport.get();
    Gpu gpu(std::move(transport));
    std::string why;
    auto queue = CommandQueue::make(gpu, &why);
    CHECK(queue != nullptr);
    auto buf = newBuffer(gpu, 4096, &why);
    CHECK(buf != nullptr);

    fakePtr->pause();
    auto cb1 = queue->commandBuffer();
    CHECK(cb1->fill(*buf, 0, 4096, 0x11));
    cb1->commit();

    auto cb2 = queue->commandBuffer();
    CHECK(cb2->fill(*buf, 0, 4096, 0x22));
    std::thread submitter([&] { cb2->commit(); });
    {
        std::unique_lock<std::mutex> g(blocking->m);
        blocking->cv.wait(g, [&] { return blocking->inSecondSubmit; });
    }
    fakePtr->resume();
    cb1->waitUntilCompleted();
    CHECK(cb1->status() == CommandBuffer::kCompleted);
    CHECK(queue->idleCommandBuffers() >= 1);
    {
        std::lock_guard<std::mutex> g(blocking->m);
        blocking->allowSecondSubmit = true;
    }
    blocking->cv.notify_all();
    submitter.join();
    cb2->waitUntilCompleted();
    CHECK(cb2->status() == CommandBuffer::kCompleted);
    CHECK_EQ(static_cast<uint8_t*>(buf->contents())[0], 0x22);
}
