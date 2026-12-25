#include "cook/sound.h"

#include <miniaudio.h>

#include <algorithm>
#include <memory>

namespace nr::cook {

Result<assets::Sound> read_sound(std::span<const std::byte> file) {
    // First to know the channels, as they are in the file.
    ma_decoder_config config = ma_decoder_config_init(ma_format_s16, 0, assets::kSoundRate);
    config.encodingFormat = ma_encoding_format_wav;
    config.resampling.linear.lpfOrder = MA_MAX_FILTER_ORDER; // cooking has the time
    ma_decoder decoder;
    if (const ma_result result = ma_decoder_init_memory(file.data(), file.size(), &config, &decoder);
        result != MA_SUCCESS) {
        return fail("it is not a sound that can be read: {}", ma_result_description(result));
    }
    const std::unique_ptr<ma_decoder, decltype(&ma_decoder_uninit)> close(&decoder, &ma_decoder_uninit);
    const size_t channels = decoder.outputChannels;
    assets::Sound sound{.channels = static_cast<uint32_t>(std::min<size_t>(channels, 2)), .samples = {}};
    std::vector<int16_t> block(channels * 4096);
    while (true) {
        ma_uint64 frames = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&decoder, block.data(), 4096, &frames);
        for (size_t frame = 0; frame < frames; ++frame) {
            for (size_t channel = 0; channel < sound.channels; ++channel) {
                sound.samples.push_back(block[frame * channels + channel]);
            }
        }
        if (result == MA_AT_END || (result == MA_SUCCESS && frames == 0)) {
            break;
        }
        if (result != MA_SUCCESS) {
            return fail("it is damaged: {}", ma_result_description(result));
        }
    }
    if (sound.samples.empty()) {
        return fail("it has no samples");
    }
    return sound;
}

} // namespace nr::cook
