#include "audio/output.h"

#include <miniaudio.h>

#include <span>
#include <utility>
#include <vector>

namespace nr::audio {

struct Output::Impl {
    ma_context context{};
    ma_device device{};
    bool has_context = false;
    bool has_device = false;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    ~Impl() {
        if (has_device) {
            ma_device_uninit(&device); // waits for the thread
        }
        if (has_context) {
            ma_context_uninit(&context);
        }
    }
};

namespace {

void fill(ma_device* device, void* output, const void* /*input*/, ma_uint32 frames) {
    static_cast<Sounds*>(device->pUserData)->render({static_cast<float*>(output), size_t{frames} * 2});
}

} // namespace

Output::Output(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

Output::~Output() = default;

Result<std::unique_ptr<Output>> Output::open(Sounds& sounds, const OutputDesc& desc) {
    // miniaudio ends its own list with a device that nobody hears, which would hide that there is none.
    std::vector<ma_backend> backends;
    for (int i = 0; i < static_cast<int>(MA_BACKEND_COUNT); ++i) {
        const auto backend = static_cast<ma_backend>(i);
        if ((backend == ma_backend_null) == desc.pretend && backend != ma_backend_custom) {
            backends.push_back(backend);
        }
    }
    auto impl = std::make_unique<Impl>();
    if (const ma_result result = ma_context_init(backends.data(), static_cast<ma_uint32>(backends.size()),
                                                 nullptr, &impl->context);
        result != MA_SUCCESS) {
        return fail("the system has no audio: {}", ma_result_description(result));
    }
    impl->has_context = true;
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate = assets::kSoundRate;
    config.dataCallback = fill;
    config.pUserData = &sounds;
    if (const ma_result result = ma_device_init(&impl->context, &config, &impl->device);
        result != MA_SUCCESS) {
        return fail("no loudspeaker could be opened: {}", ma_result_description(result));
    }
    impl->has_device = true;
    if (const ma_result result = ma_device_start(&impl->device); result != MA_SUCCESS) {
        return fail("the loudspeaker '{}' did not start: {}", impl->device.playback.name,
                    ma_result_description(result));
    }
    return std::unique_ptr<Output>(new Output(std::move(impl)));
}

std::string Output::name() const {
    return impl_->device.playback.name;
}

} // namespace nr::audio
