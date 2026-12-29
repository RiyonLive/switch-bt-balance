/*
 * BT Balance: left/right balance for Bluetooth audio on Switch (Atmosphere).
 * Intercepts btdrv SendAudioData (cmd 141) and scales the PCM samples.
 * Every other btdrv command is forwarded untouched.
 * Startup code adapted from MissionControl (c) ndeadly, GPL-2.0.
 */
#include <stratosphere.hpp>
#include <cstdlib>
#include <cstring>

/* in: u32 audio_handle, pointer buffer with PCM. out: u64 transferred size. */
#define AMS_BTAUDIO_MITM_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, 141, ams::Result, SendAudioData, \
        (u32 audio_handle, const ams::sf::InPointerBuffer &buffer, ams::sf::Out<u64> transferred), \
        (audio_handle, buffer, transferred))

AMS_SF_DEFINE_MITM_INTERFACE(ams::mitm::btbalance, IBtAudioMitmInterface, AMS_BTAUDIO_MITM_INTERFACE_INFO, 0x7B1A7CE5)

namespace ams::mitm::btbalance {

    namespace {

        constexpr const char *BalancePath = "sdmc:/config/bt-balance/balance.txt";
        constexpr const char *SeenPath    = "sdmc:/config/bt-balance/audio_seen.txt";
        constexpr size_t BufferSize = 0x1000;

        /* -100 = only left, 0 = centre, 100 = only right. */
        constinit std::atomic<int> g_balance{0};
        constinit std::atomic<bool> g_audio_seen{false};

        /* Only the single IPC server thread touches this. */
        alignas(0x40) constinit u8 g_scratch[BufferSize];

        void Scale(s16 *samples, size_t count, int balance) {
            const int left  = balance > 0 ? 100 - balance : 100;
            const int right = balance < 0 ? 100 + balance : 100;
            for (size_t i = 0; i + 1 < count; i += 2) {
                samples[i]     = static_cast<s16>(samples[i]     * left  / 100);
                samples[i + 1] = static_cast<s16>(samples[i + 1] * right / 100);
            }
        }

        class BtAudioMitmService : public sf::MitmServiceImplBase {
            public:
                using MitmServiceImplBase::MitmServiceImplBase;

                static bool ShouldMitm(const sm::MitmProcessInfo &) { return true; }

                Result SendAudioData(u32 audio_handle, const sf::InPointerBuffer &buffer, sf::Out<u64> transferred) {
                    g_audio_seen = true;

                    const void *data = buffer.GetPointer();
                    const size_t size = buffer.GetSize();
                    const int balance = g_balance;

                    if (balance != 0 && size <= BufferSize) {
                        /* Only touch audio that is confirmed to be 16-bit stereo. */
                        struct { u32 channels; s32 sample_rate; u32 bits; } pcm = {};
                        const ::Result prc = serviceMitmDispatchInOut(m_forward_service.get(), 139, audio_handle, pcm);
                        if (R_SUCCEEDED(prc) && pcm.channels != 0 && pcm.bits == 16) {
                            std::memcpy(g_scratch, data, size);
                            Scale(reinterpret_cast<s16 *>(g_scratch), size / sizeof(s16), balance);
                            data = g_scratch;
                        }
                    }

                    u64 out = 0;
                    R_TRY(serviceMitmDispatchInOut(m_forward_service.get(), 141, audio_handle, out,
                        .buffer_attrs = { SfBufferAttr_HipcPointer | SfBufferAttr_In },
                        .buffers = { { data, size } },
                    ));
                    transferred.SetValue(out);
                    R_SUCCEED();
                }
        };
        static_assert(IsIBtAudioMitmInterface<BtAudioMitmService>);

        struct ServerOptions {
            static constexpr size_t PointerBufferSize   = BufferSize;
            static constexpr size_t MaxDomains          = 0;
            static constexpr size_t MaxDomainObjects    = 0;
            static constexpr bool CanDeferInvokeRequest = false;
            static constexpr bool CanManageMitmServers  = true;
        };

        class ServerManager final : public sf::hipc::ServerManager<1, ServerOptions, 30> {
            private:
                virtual Result OnNeedsToAccept(int, Server *server) override {
                    std::shared_ptr<::Service> fsrv;
                    sm::MitmProcessInfo client_info;
                    server->AcknowledgeMitmSession(std::addressof(fsrv), std::addressof(client_info));
                    return this->AcceptMitmImpl(server, sf::CreateSharedObjectEmplaced<IBtAudioMitmInterface, BtAudioMitmService>(decltype(fsrv)(fsrv), client_info), fsrv);
                }
        };

        ServerManager g_server_manager;

        alignas(os::ThreadStackAlignment) constinit u8 g_stack[0x2000];
        constinit os::ThreadType g_thread;

        void ServerThread(void *) {
            R_ABORT_UNLESS((g_server_manager.RegisterMitmServer<BtAudioMitmService>(0, sm::ServiceName::Encode("btdrv"))));
            g_server_manager.LoopProcess();
        }

        /* Reads the slider value and records whether Bluetooth audio reached us. */
        void ConfigLoop() {
            bool seen_written = false;
            while (true) {
                fs::FileHandle file;
                if (R_SUCCEEDED(fs::OpenFile(std::addressof(file), BalancePath, fs::OpenMode_Read))) {
                    char text[16] = {};
                    size_t read = 0;
                    if (R_SUCCEEDED(fs::ReadFile(std::addressof(read), file, 0, text, sizeof(text) - 1))) {
                        g_balance = std::clamp(std::atoi(text), -100, 100);
                    }
                    fs::CloseFile(file);
                }

                if (g_audio_seen && !seen_written) {
                    static_cast<void>(fs::CreateFile(SeenPath, 0));
                    seen_written = true;
                }

                os::SleepThread(TimeSpan::FromMilliSeconds(500));
            }
        }

        alignas(0x40) constinit u8 g_heap_memory[64_KB];
        constinit lmem::HeapHandle g_heap;

        void *Allocate(size_t size) { return lmem::AllocateFromExpHeap(g_heap, size); }
        void Deallocate(void *p, size_t) { lmem::FreeToExpHeap(g_heap, p); }

    }

}

namespace ams {

    namespace init {

        void InitializeSystemModule() {
            R_ABORT_UNLESS(sm::Initialize());
            fs::InitializeForSystem();
            fs::SetAllocator(mitm::btbalance::Allocate, mitm::btbalance::Deallocate);
            fs::SetEnabledAutoAbort(false);
            R_ABORT_UNLESS(fs::MountSdCard("sdmc"));
        }

        void FinalizeSystemModule() { }

        void Startup() {
            using namespace mitm::btbalance;
            g_heap = lmem::CreateExpHeap(g_heap_memory, sizeof(g_heap_memory), lmem::CreateOption_ThreadSafe);
        }

    }

    void NORETURN Exit(int) { AMS_ABORT("Exit called"); }

    void Main() {
        using namespace mitm::btbalance;
        R_ABORT_UNLESS(os::CreateThread(&g_thread, ServerThread, nullptr, g_stack, sizeof(g_stack), -11));
        os::StartThread(&g_thread);
        ConfigLoop();
    }

}

void *operator new(size_t size) { return ams::mitm::btbalance::Allocate(size); }
void *operator new(size_t size, const std::nothrow_t &) { return ams::mitm::btbalance::Allocate(size); }
void operator delete(void *p) { ams::mitm::btbalance::Deallocate(p, 0); }
void operator delete(void *p, size_t size) { ams::mitm::btbalance::Deallocate(p, size); }
