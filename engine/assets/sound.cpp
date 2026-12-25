#include "assets/sound.h"

#include "data/binary.h"

#include <string_view>
#include <utility>

namespace nr::assets {

std::vector<std::byte> encode_wav(const Sound& sound) {
    const auto bytes = static_cast<uint32_t>(sound.samples.size() * sizeof(int16_t));
    const auto frame = static_cast<uint16_t>(sound.channels * sizeof(int16_t));
    data::BinaryWriter out;
    const auto tag = [&](std::string_view text) { out.raw(text.data(), text.size()); };
    tag("RIFF");
    out.pod(uint32_t{36} + bytes);
    tag("WAVEfmt ");
    out.pod(uint32_t{16});
    out.pod(uint16_t{1}); // plain samples
    out.pod(static_cast<uint16_t>(sound.channels));
    out.pod(kSoundRate);
    out.pod(kSoundRate * frame);
    out.pod(frame);
    out.pod(uint16_t{16});
    tag("data");
    out.pod(bytes);
    out.raw(sound.samples.data(), bytes);
    return std::move(out.bytes);
}

} // namespace nr::assets
